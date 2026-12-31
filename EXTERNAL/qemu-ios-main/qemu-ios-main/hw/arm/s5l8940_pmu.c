/*
 * The A5 boards' Dialog PMUs, on i2c0: the iPhone 4S's D1881 at 0x74 (DT pmu,d1881) and the iPad 2's D1946 at
 * 0x3c (pmu,d1946). They are the same design with the registers moved (S5L8940PMULayout; the D1946's are at the end of
 * this comment). A register file with the parts AppleD1881PMU (10B329, text 0x80aea268) is seen to depend on:
 *
 *   0x01-0x07  EVENT_A..G, read by the interrupt handler (7 bytes at once)
 *              and cleared by that read; EVENT_B bit 0x20 is "ADC done".
 *   0x08-0x0d  STATUS_A..F: a USB host's cable (VBUS) and charging, see pmu_reset.
 *   0x0e-0x14  IRQ_MASK_A..G, 1 = masked (start writes ff 5f ff ff ...).
 *   0x30-0x3f  the part's own GPIOs, one register each; bit 1 is an output's level. The machine wires 0xa,
 *              the Wi-Fi chip's reset (gpio-out "gpio" 0-15).
 *   0x61-0x6b  the first eleven GPIOs again: the platform function 'GPIO' (10B329 0x80aed47c) sets bit 1
 *              here once iOS runs, so this is where a driver pulses the Wi-Fi chip's reset.
 *   0x43       ADC control: channel in [4:0], 0x20 starts a conversion (the
 *              driver also sets 0x40/0x80 for some channels), cleared after.
 *   0x44-0x45  ADC result: [3:0] of 0x44 are the low nibble, 0x45 the high
 *              byte of a 12-bit value (_readADCGated: (lo & 0xf) | hi << 4).
 *   0x5d-0x60  the RTC counter, 32-bit little-endian seconds, read twice
 *              until stable (FUN_80aec388); 0xa4-0xa7 is the offset the RTC
 *              class adds to it (setCurrentDateTime writes it).
 *   0x96       system control: 0x2b (after 0xa1 <- 0) is the kernel's
 *              "pmu restart"; the part resets the SoC, and so does this.
 *   0x15       bit 0 is standby: the kernel's halt ("pmu go stdby", 10B329
 *              0x80aed7a0) sets it last and waits for the power to go. The
 *              machine powers off (QEMU's guest shutdown).
 *   0xaf       written by that same halt (0x10, or 0x90) when a cable powers
 *              the phone: it restarts instead, and iBoot shows the battery
 *              charging with iOS off until the power button. There is no
 *              iBoot here, so a restart that follows that write powers the
 *              machine off as well.
 *
 * The buttons: the part sees the menu (Home) and hold (power) buttons too, and a press sets EVENT_A
 * bit 0 or 1 (gpio-in "button" 0 and 1, wired by the machine next to the GPIO pins). Awake, the
 * kernel keeps both masked (IRQ_MASK_A ends at 0xc7) and only reads them with the other events; they
 * are the wake reason the DT's wake_button_menu / wake_button_hold report: the PMU function 'STAT'
 * 0x180 / 0x181 (AppleD1881PMU 0x80aee18c: argument bit 7 = the events latched at the last interrupt,
 * register (arg & 0x3f) >> 3, bit arg & 7, else STATUS_A + that register; dock acc_detect is 'STAT' 5,
 * STATUS_A bit 5).
 *
 * The interrupt line is the DT's GPIO 0x0d (active low); the model's
 * gpio-out 0 is 1 while an unmasked event is pending. Everything else holds
 * what was written and reads it back; -trace s5l8940_pmu* shows what the
 * kernel asks for.
 *
 * The D1946, from AppleD1946PMU (k93 10B329, text 0x80c40000):
 *
 *   0x01-0x09, 0x0a-0x0f, 0x12-0x1a  EVENT, STATUS and IRQ_MASK: two more event bytes, and everything after moves.
 *   0x0c-0x0e  STATUS_C..E are the GPIOs' input levels (0x80c417f8), "gpio-levels" here.
 *   0x1b       standby, the D1881's 0x15; 0x80 is its 0x96, with the same 0x2b. 0x2f there arms a watchdog.
 *   0x61-0x72  all 18 GPIOs, once each.
 *   0x1e       the page: a register address has 10 bits, and the high ones go here first (0x80c4025c). Page 1
 *              shares page 0's registers below 0x57: the driver doesn't go back for those.
 *   0x15d-0x15f  the self-test ADC: a mux and 0x80 start it, and 0x80 left standing afterwards is a failure.
 * The ADC (0x43-0x45), its muxes and scalings, the RTC (0x5d, 0xa4) and the halt reason (0xaf) are the D1881's.
 */
#include "qemu/osdep.h"
#include "qemu/module.h"
#include "qemu/timer.h"
#include "hw/i2c/i2c.h"
#include "hw/core/irq.h"
#include "hw/arm/s5l8940.h"
#include "migration/vmstate.h"
#include "system/runstate.h"
#include "trace.h"

OBJECT_DECLARE_TYPE(S5L8940PMUState, S5L8940PMUClass, S5L8940_PMU)

/* Where each part keeps what they have in common. */
typedef struct S5L8940PMULayout {
    uint8_t events;             /* EVENT and IRQ_MASK registers; the events start at 0x01 */
    uint8_t status_a;           /* STATUS_A..F, read 6 at once */
    uint8_t irq_mask_a;
    uint8_t standby;
    uint8_t sys_control;
    uint8_t gpio, gpios;        /* the GPIOs, one register each */
    uint8_t gpio_fn, gpio_fns;  /* the first of them again, as the 'GPIO' function sets them (0: once is all) */
    uint8_t gpio_levels;        /* the GPIOs' input levels, a bit each (0: not modeled) */
    uint8_t page;               /* the register that holds an address's high bits (0: one page) */
} S5L8940PMULayout;

static const S5L8940PMULayout pmu_d1881 = {
    .events = 7, .status_a = 0x08, .irq_mask_a = 0x0e, .standby = 0x15, .sys_control = 0x96,
    .gpio = 0x30, .gpios = 16, .gpio_fn = 0x61, .gpio_fns = 11,
};

static const S5L8940PMULayout pmu_d1946 = {
    .events = 9, .status_a = 0x0a, .irq_mask_a = 0x12, .standby = 0x1b, .sys_control = 0x80,
    .gpio = 0x61, .gpios = 18, .gpio_levels = 0x0c, .page = 0x1e,
};

#define PMU_MAX_GPIOS       18
#define PMU_PAGES           3
#define PMU_PAGE1_OWN       0x57        /* page 1's own registers start here */

#define PMU_EVENT_A         0x01
#define PMU_EVENT_B_ADC     0x20
#define PMU_EVENT_A_VBUS    0x08        /* PMU interrupt 3: the power source re-reads the status */
#define PMU_EVENT_A_MENU    0x01        /* the Home button pressed ('STAT' 0x180) */
#define PMU_EVENT_A_HOLD    0x02        /* the power button pressed ('STAT' 0x181) */
#define PMU_EVENT_A_USB     0x40
#define PMU_STATUS_A_VBUS       0x08
#define PMU_STATUS_A_VBUS_RE    0x40    /* VBUS as a re-attach reads it */
#define PMU_STATUS_B_CHARGING   0x02
#define PMU_GPIO_HIGH       0x02
#define PMU_ADC_CTRL        0x43
#define PMU_ADC_START       0x20
#define PMU_ADC_RES_L       0x44
#define PMU_ADC_RES_H       0x45
#define PMU_RTC_COUNT       0x5d
#define PMU_SYS_RESTART     0x2b
#define PMU_STANDBY_GO      0x01
#define PMU_HALT_REASON     0xaf
#define PMU_HALT_ON_CABLE   0x10
#define PMU_TEST_ADC        0x15d
#define PMU_TEST_ADC_START  0x80

struct S5L8940PMUClass {
    I2CSlaveClass parent_class;
    const S5L8940PMULayout *layout;
};

struct S5L8940PMUState {
    I2CSlave parent_obj;
    const S5L8940PMULayout *at;
    qemu_irq irq;
    qemu_irq gpio[PMU_MAX_GPIOS];
    uint8_t regs[PMU_PAGES * 256];
    uint8_t ptr;
    bool ptr_set;           /* the first byte of a write names the register */
    uint32_t rtc_latch;     /* the counter as of the read of its first byte */
    bool vbus_broken;       /* the "vbus" input is low (for a few ms, so not saved) */
    uint32_t vbat_mv;       /* "vbat-mv": the battery's voltage, ADC muxes 0 and 4 */
    uint32_t gpio_levels;   /* "gpio-levels": what the GPIO inputs read, a bit each */
};

/*
 * The guest's own power-off, latched for the app bridge (qemu_ios_ui_guest_shutdown_confirmed), as the
 * A4's D1815 does it: the standby write, or a halt with the cable in. The volume is unmounted by then.
 */
static int pmu_shutdown_confirmed;

bool s5l8940_pmu_guest_shutdown_confirmed(void)
{
    return qatomic_read(&pmu_shutdown_confirmed);
}

static void pmu_update_irq(S5L8940PMUState *s)
{
    bool pending = false;

    for (int i = 0; i < s->at->events; i++) {
        pending |= (s->regs[PMU_EVENT_A + i] & ~s->regs[s->at->irq_mask_a + i]) != 0;
    }
    qemu_set_irq(s->irq, pending);
}

/*
 * A 12-bit reading per ADC mux (AppleD1881PMU's conversions, FUN_80aec9b0, the same scalings as the
 * A4 boards' D1815): a phone at room temperature on a USB host's cable.
 *   0, 4   vcc_main, vbat: mV = 2500 + raw * 2000 / 4096, from the "vbat-mv" property (default
 *          4037, settable at run time). The power source reads vbat at boot and looks it up in its
 *          battery-data curve (family 3: 4037 mV is ~80%), and that estimate is the level SpringBoard
 *          shows (mid-scale, 3500 mV, was ~2%, red); the machine derives vbat-mv from its battery-level.
 *   6      the dock's D+/D- (otgphyctrl dmon_voltage): 0 V, a host's pull-downs; both lines above
 *          1 V would make it a charger brick.
 *   2, 7, 11-14  NTCs, 10 kOhm at 25 C behind a 50 uA source: 0x333.
 *   8      tjunc, 26 C + 0.32 C * (0x425 - raw): 0x418 is 30 C.
 *   15     vbus, V = raw * 88 / 65536: 5.0 V.
 * Every other mux reads mid-scale.
 */
static uint16_t pmu_adc_sample(S5L8940PMUState *s, unsigned chan)
{
    switch (chan) {
    case 0:
    case 4:
        return MIN((MAX(s->vbat_mv, 2500) - 2500) * 4096 / 2000, 0xfff);
    case 6:
        return 0;
    case 2: case 7: case 11: case 12: case 13: case 14:
        return 0x333;
    case 8:
        return 0x418;
    case 15:
        return s->vbus_broken ? 0 : 0xe8c;
    default:
        return 0x800;
    }
}

static void pmu_adc_start(S5L8940PMUState *s, uint8_t ctrl)
{
    uint16_t v = pmu_adc_sample(s, ctrl & 0x1f);

    s->regs[PMU_ADC_RES_L] = v & 0xf;
    s->regs[PMU_ADC_RES_H] = v >> 4;
    s->regs[PMU_EVENT_A + 1] |= PMU_EVENT_B_ADC;
    pmu_update_irq(s);
}

static int pmu_event(I2CSlave *i2c, enum i2c_event event)
{
    S5L8940PMUState *s = S5L8940_PMU(i2c);

    if (event == I2C_START_SEND) {
        s->ptr_set = false;
    }
    return 0;
}

/* The register the pointer names, in the page the guest last chose. */
static unsigned pmu_address(S5L8940PMUState *s, uint8_t ptr)
{
    unsigned page = s->at->page ? MIN(s->regs[s->at->page], PMU_PAGES - 1) : 0;

    if (ptr == s->at->page || (page == 1 && ptr < PMU_PAGE1_OWN)) {
        page = 0;
    }
    return page * 256 + ptr;
}

static int pmu_send(I2CSlave *i2c, uint8_t data)
{
    S5L8940PMUState *s = S5L8940_PMU(i2c);
    unsigned reg;

    if (!s->ptr_set) {
        s->ptr = data;
        s->ptr_set = true;
        return 0;
    }
    reg = pmu_address(s, s->ptr++);
    trace_s5l8940_pmu_write(reg, data);
    s->regs[reg] = data;
    if (reg == s->at->sys_control && data == PMU_SYS_RESTART) {
        if (s->regs[PMU_HALT_REASON] & PMU_HALT_ON_CABLE) {
            qatomic_set(&pmu_shutdown_confirmed, 1);
            qemu_system_shutdown_request(SHUTDOWN_CAUSE_GUEST_SHUTDOWN);
        } else {
            qemu_system_reset_request(SHUTDOWN_CAUSE_GUEST_RESET);
        }
    } else if (reg == s->at->standby && (data & PMU_STANDBY_GO)) {
        qatomic_set(&pmu_shutdown_confirmed, 1);
        qemu_system_shutdown_request(SHUTDOWN_CAUSE_GUEST_SHUTDOWN);
    } else if (reg == PMU_ADC_CTRL && (data & PMU_ADC_START)) {
        pmu_adc_start(s, data);
    } else if (s->at->page && reg == PMU_TEST_ADC) {
        s->regs[reg] = data & ~PMU_TEST_ADC_START;      /* done at once, and well */
    } else if (reg >= s->at->gpio && reg < s->at->gpio + s->at->gpios) {
        qemu_set_irq(s->gpio[reg - s->at->gpio], !!(data & PMU_GPIO_HIGH));
    } else if (reg >= s->at->gpio_fn && reg < s->at->gpio_fn + s->at->gpio_fns) {
        qemu_set_irq(s->gpio[reg - s->at->gpio_fn], !!(data & PMU_GPIO_HIGH));
    } else if (reg >= s->at->irq_mask_a && reg < s->at->irq_mask_a + s->at->events) {
        pmu_update_irq(s);
    }
    return 0;
}

static uint8_t pmu_recv(I2CSlave *i2c)
{
    S5L8940PMUState *s = S5L8940_PMU(i2c);
    unsigned reg = pmu_address(s, s->ptr++), level = reg - s->at->gpio_levels;
    uint8_t v;

    if (reg == PMU_RTC_COUNT) {
        s->rtc_latch = qemu_clock_get_ns(QEMU_CLOCK_HOST) / NANOSECONDS_PER_SECOND;
    }
    if (reg >= PMU_RTC_COUNT && reg < PMU_RTC_COUNT + 4) {
        v = s->rtc_latch >> (8 * (reg - PMU_RTC_COUNT));
    } else if (s->at->gpio_levels && level < DIV_ROUND_UP(s->at->gpios, 8)) {
        v = s->gpio_levels >> (8 * level);
    } else {
        v = s->regs[reg];
    }
    trace_s5l8940_pmu_read(reg, v);
    if (reg >= PMU_EVENT_A && reg < PMU_EVENT_A + s->at->events) {
        s->regs[reg] = 0;               /* events clear on read */
        pmu_update_irq(s);
    }
    return v;
}

static void pmu_reset(DeviceState *dev)
{
    S5L8940PMUState *s = S5L8940_PMU(dev);

    memset(s->regs, 0, sizeof(s->regs));
    memset(s->regs + s->at->irq_mask_a, 0xff, s->at->events);
    /*
     * A USB host's cable on the dock connector, as a phone left on a computer. The power source
     * (FUN_80aeff38) takes VBUS from STATUS_A bit 3 (bit 6 on a re-attach) and publishes it as
     * AppleUSBCableDetect; with VBUS present and no charger-sleep-interval it keeps idle sleep off
     * ("disabling idle sleep"), as on hardware. That matters here: the AP's hibernate ("pmu go hib")
     * is not modeled, and a guest that slept after Auto-Lock never came back. STATUS_B 0x02 is
     * charging. The cable's event (EVENT_A bit 3, and bit 6 the wake decoder calls "usb") is pending
     * from power-on; the driver evaluates the port at start anyway.
     */
    s->regs[s->at->status_a] = PMU_STATUS_A_VBUS | PMU_STATUS_A_VBUS_RE;
    s->regs[s->at->status_a + 1] = PMU_STATUS_B_CHARGING;
    s->regs[PMU_EVENT_A] = PMU_EVENT_A_VBUS | PMU_EVENT_A_USB;
    s->ptr = 0;
    s->ptr_set = false;
    s->rtc_latch = 0;
    qemu_irq_lower(s->irq);
    for (int i = 0; i < PMU_MAX_GPIOS; i++) {
        qemu_irq_lower(s->gpio[i]);
    }
    qatomic_set(&pmu_shutdown_confirmed, 0);   /* powered on again */
}

/* The TriStar breaks the cable's power for a moment to see that it can (s5l8940_tristar.c): only the voltage shows it. */
static void pmu_vbus(void *opaque, int n, int level)
{
    S5L8940_PMU(opaque)->vbus_broken = !level;
}

static void pmu_button(void *opaque, int n, int level)
{
    S5L8940PMUState *s = opaque;

    if (level) {
        s->regs[PMU_EVENT_A] |= n ? PMU_EVENT_A_HOLD : PMU_EVENT_A_MENU;
        pmu_update_irq(s);
    }
}

static void pmu_init(Object *obj)
{
    S5L8940PMUState *s = S5L8940_PMU(obj);

    s->at = S5L8940_PMU_GET_CLASS(obj)->layout;
    qdev_init_gpio_out(DEVICE(obj), &s->irq, 1);
    qdev_init_gpio_out_named(DEVICE(obj), s->gpio, "gpio", PMU_MAX_GPIOS);
    qdev_init_gpio_in_named(DEVICE(obj), pmu_button, "button", 2);
    qdev_init_gpio_in_named(DEVICE(obj), pmu_vbus, "vbus", 1);
    s->vbat_mv = 4037;
    object_property_add_uint32_ptr(obj, "vbat-mv", &s->vbat_mv, OBJ_PROP_FLAG_READWRITE);
    object_property_add_uint32_ptr(obj, "gpio-levels", &s->gpio_levels, OBJ_PROP_FLAG_READWRITE);
}

static const VMStateDescription vmstate_pmu = {
    .name = TYPE_S5L8940_PMU,
    .version_id = 1,
    .minimum_version_id = 1,
    .fields = (const VMStateField[]) {
        VMSTATE_I2C_SLAVE(parent_obj, S5L8940PMUState),
        VMSTATE_UINT8_ARRAY(regs, S5L8940PMUState, PMU_PAGES * 256),
        VMSTATE_UINT8(ptr, S5L8940PMUState),
        VMSTATE_BOOL(ptr_set, S5L8940PMUState),
        VMSTATE_UINT32(rtc_latch, S5L8940PMUState),
        VMSTATE_END_OF_LIST()
    }
};

static void pmu_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    I2CSlaveClass *k = I2C_SLAVE_CLASS(klass);

    k->event = pmu_event;
    k->send = pmu_send;
    k->recv = pmu_recv;
    dc->vmsd = &vmstate_pmu;
    device_class_set_legacy_reset(dc, pmu_reset);
}

static void pmu_part_class_init(ObjectClass *klass, const void *data)
{
    S5L8940_PMU_CLASS(klass)->layout = data;
}

static const TypeInfo pmu_types[] = {
    {
        .name          = TYPE_S5L8940_PMU,
        .parent        = TYPE_I2C_SLAVE,
        .abstract      = true,
        .instance_size = sizeof(S5L8940PMUState),
        .instance_init = pmu_init,
        .class_size    = sizeof(S5L8940PMUClass),
        .class_init    = pmu_class_init,
    }, {
        .name          = TYPE_S5L8940_D1881,
        .parent        = TYPE_S5L8940_PMU,
        .class_init    = pmu_part_class_init,
        .class_data    = &pmu_d1881,
    }, {
        .name          = TYPE_S5L8940_D1946,
        .parent        = TYPE_S5L8940_PMU,
        .class_init    = pmu_part_class_init,
        .class_data    = &pmu_d1946,
    },
};

DEFINE_TYPES(pmu_types)
