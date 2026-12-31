/*
 * TriStar (NXP CBTL1608, DT tristar,cbtl1608), the chip behind the Lightning connector: it switches the connector's pins
 * and asks what is plugged in for its id. On i2c0 at 0x1a. A USB host's cable is always in here, as in the PMU model.
 *
 * Without it the iPad mini never got past the Apple logo: its dock (dock,9pin) is AppleTriStarDock's, and USB, the
 * charger, Wi-Fi's USB port and the codec all wait for the dock. From that driver (p105 10B329, text 0x80a4ed8c):
 *
 *   0x01-0x05  the switches and the id bus's control: kept as written. 1 in 0x05 breaks the cable's power for a moment.
 *   0x0c       status: bit 2 clear while something is plugged in, bit 7 set once its id is known, bit 6 which way round,
 *              bits 0-1 power from the cable. Its chip lets that through once it has the command 0x70, and the driver
 *              checks that it's gone while 0x05 is 1 ("power handshake verification failed", and USB stays shut). On the
 *              iPod touch 5 8.x measures the voltage at the PMU instead, so the output "power" goes there.
 *   0x0d       events, cleared by the read: bit 2 plugged in or out, bit 3 an id came, bit 4 a command was answered,
 *              bit 5 it wasn't
 *   0x0e       which events don't interrupt (the driver writes 0xc0 or 0xc1); the line is active high
 *   0x0f       the revision
 *   0x20...    the command for the cable, 0x74 and the system's id at first, which the driver reads too (without it, a
 *              panic: "could not find system ID")
 *   0x40       bit 0 sends it
 *   up to 0x3f the cable's answer, last byte first: the command + 1, then its data. The id's is 0x75 and six bytes.
 *
 *   iOS 8 and later ask for more (0x76 to 0x84) before the id counts as complete.
 */
#include "qemu/osdep.h"
#include "qemu/module.h"
#include "qemu/log.h"
#include "qemu/timer.h"
#include "hw/i2c/i2c.h"
#include "hw/core/irq.h"
#include "hw/arm/s5l8940.h"
#include "migration/vmstate.h"

OBJECT_DECLARE_SIMPLE_TYPE(TriStarState, TRISTAR)

#define TS_BUS          0x05
#define TS_BUS_BREAK    0x01
#define TS_STATUS       0x0c
#define TS_STATUS_POWER 0x03
#define TS_STATUS_ID    0x80
#define TS_EVENT        0x0d
#define TS_EVENT_PLUG   0x04
#define TS_EVENT_ID     0x08
#define TS_EVENT_ANSWER 0x10
#define TS_EVENT_SILENT 0x20
#define TS_MASK         0x0e
#define TS_REVISION     0x0f
#define TS_REQUEST      0x20
#define TS_POWER_ON     0x70
#define TS_GET_ID       0x74
#define TS_ANSWER_END   0x40            /* the answer's first byte is just below; the register itself: */
#define TS_SEND         0x40
#define TS_PLUG_IN_MS   300             /* from the driver's start: it clears what happened before */
#define TS_ID_READ_MS   1000            /* how long an answer waits for the driver to read the id */
#define TS_ANSWER_MAX   21              /* the longest answer: a command's byte and a serial number */

struct TriStarState {
    I2CSlave parent_obj;
    qemu_irq irq;
    qemu_irq power;                     /* the cable's power reaches the device */
    QEMUTimer *timer;                   /* raises the events in "coming" */
    uint8_t coming;
    uint8_t regs[0x80];
    uint8_t reg;
    bool addressing;                    /* the next byte written names the register */
    bool plugged;                       /* the driver was told of the cable */
    bool id_unread;                     /* and hasn't read its id since */
    bool powered;                       /* the cable's chip lets the power through */
};

static void ts_update(TriStarState *s)
{
    qemu_set_irq(s->irq, (s->regs[TS_EVENT] & ~s->regs[TS_MASK]) != 0);
}

static void ts_raise(TriStarState *s, uint8_t events, int ms)
{
    s->coming |= events;
    timer_mod(s->timer, qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) + ms);
}

/* What a USB cable's chip answers a command, for the driver to read. False: nothing. */
static bool ts_answer(TriStarState *s, uint8_t command)
{
    static const struct {
        uint8_t length;
        uint8_t bytes[TS_ANSWER_MAX + 1];
    } answers[] = {
        { 7, { 0x75, 0x10, 0x0c, 0x00, 0x00, 0x00, 0x00 } },
        { 2, { 0x71, 0x93 } },
        { 5, { 0x73, 0x80, 0x00, 0xc0, 0x00 } },
        { 11, { 0x77, 0x02, 0x01, 0x02, 0x80, 0x60, 0x01, 0x39, 0x3a, 0x44, 0x3e } },   /* maker, model, revision, flags, serial */
        { 21, "\x79" "QEMU0000000000000001" },      /* the chip's serial number */
        { 21, "\x7b" "QEMU0000000000000002" },      /* the cable's */
        { 5, { 0x83, 0x00, 0x00, 0x00, 0x00 } },    /* its firmware */
        { 3, { 0x85, 0x00, 0x00 } },                /* thanks: 0x84 tells the cable which iOS this is */
    };

    for (int i = 0; i < ARRAY_SIZE(answers); i++) {
        if (answers[i].bytes[0] == (command | 1)) {
            for (int n = 0; n < answers[i].length; n++) {
                s->regs[TS_ANSWER_END - 1 - n] = answers[i].bytes[n];
            }
            s->powered |= command == TS_POWER_ON;
            return true;
        }
    }
    qemu_log_mask(LOG_UNIMP, "tristar: no answer to 0x%02x\n", command);
    return false;
}

/*
 * The cable's id and the answer to a command are read in the same place, so an answer waits until the driver has read the
 * id: iOS sends a command while the cable is still coming in, and read that answer as the id, up to 0.1 s later. It took
 * the cable for unplugged then.
 */
static void ts_tick(void *opaque)
{
    TriStarState *s = opaque;

    if (s->coming & TS_EVENT_ID) {
        ts_answer(s, TS_GET_ID);
        s->plugged = s->id_unread = true;
        s->regs[TS_EVENT] |= TS_EVENT_PLUG | TS_EVENT_ID;
        s->coming &= TS_EVENT_ANSWER;
        if (s->coming) {
            ts_raise(s, 0, TS_ID_READ_MS);
        }
    } else if (s->coming) {
        s->regs[TS_EVENT] |= ts_answer(s, s->regs[TS_REQUEST]) ? TS_EVENT_ANSWER : TS_EVENT_SILENT;
        s->coming = 0;
        s->id_unread = false;
    }
    ts_update(s);
}

static int ts_event(I2CSlave *i2c, enum i2c_event event)
{
    if (event == I2C_START_SEND) {
        TRISTAR(i2c)->addressing = true;
    }
    return 0;
}

static uint8_t ts_recv(I2CSlave *i2c)
{
    TriStarState *s = TRISTAR(i2c);
    uint8_t reg = s->reg++ & 0x7f, value = s->regs[reg];

    if (reg == TS_STATUS && s->powered && s->regs[TS_BUS] != TS_BUS_BREAK) {
        value |= TS_STATUS_POWER;
    }
    if (reg == TS_EVENT) {
        s->regs[TS_EVENT] = 0;
        ts_update(s);
    } else if (reg == TS_ANSWER_END - 1 && s->id_unread) {
        s->id_unread = false;
        if (s->coming) {
            ts_raise(s, 0, 2);
        }
    }
    return value;
}

static int ts_send(I2CSlave *i2c, uint8_t data)
{
    TriStarState *s = TRISTAR(i2c);
    uint8_t reg;

    if (s->addressing) {
        s->addressing = false;
        s->reg = data;
        return 0;
    }
    reg = s->reg++ & 0x7f;
    if (reg < TS_STATUS || reg == TS_MASK || (reg >= TS_REQUEST && reg < TS_REQUEST + 0x10)) {
        s->regs[reg] = data;
    }
    if (reg == TS_BUS) {
        qemu_set_irq(s->power, data != TS_BUS_BREAK);
    }
    if (reg == TS_MASK) {
        ts_update(s);
        if (!s->plugged) {
            ts_raise(s, TS_EVENT_ID, TS_PLUG_IN_MS);
        }
    } else if (reg == TS_SEND && (data & 1)) {
        ts_raise(s, TS_EVENT_ANSWER, s->id_unread ? TS_ID_READ_MS : 2);
    }
    return 0;
}

static void ts_reset(DeviceState *dev)
{
    static const uint8_t request[] = { TS_GET_ID, 0x00, 0x02 };
    TriStarState *s = TRISTAR(dev);

    timer_del(s->timer);
    s->coming = 0;
    memset(s->regs, 0, sizeof(s->regs));
    memcpy(&s->regs[TS_REQUEST], request, sizeof(request));
    ts_answer(s, TS_GET_ID);
    s->regs[TS_STATUS] = TS_STATUS_ID;
    s->regs[TS_MASK] = 0xff;
    s->regs[TS_REVISION] = 0x01;
    s->reg = 0;
    s->addressing = true;
    s->plugged = s->id_unread = s->powered = false;
    qemu_set_irq(s->power, 1);
    ts_update(s);
}

static void ts_init(Object *obj)
{
    TriStarState *s = TRISTAR(obj);

    qdev_init_gpio_out(DEVICE(obj), &s->irq, 1);
    qdev_init_gpio_out_named(DEVICE(obj), &s->power, "power", 1);
    s->timer = timer_new_ms(QEMU_CLOCK_VIRTUAL, ts_tick, s);
}

static const VMStateDescription vmstate_tristar = {
    .name = TYPE_TRISTAR,
    .version_id = 1,
    .minimum_version_id = 1,
    .fields = (const VMStateField[]) {
        VMSTATE_I2C_SLAVE(parent_obj, TriStarState),
        VMSTATE_TIMER_PTR(timer, TriStarState),
        VMSTATE_UINT8(coming, TriStarState),
        VMSTATE_UINT8_ARRAY(regs, TriStarState, 0x80),
        VMSTATE_UINT8(reg, TriStarState),
        VMSTATE_BOOL(addressing, TriStarState),
        VMSTATE_BOOL(plugged, TriStarState),
        VMSTATE_BOOL(id_unread, TriStarState),
        VMSTATE_BOOL(powered, TriStarState),
        VMSTATE_END_OF_LIST()
    }
};

static void ts_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    I2CSlaveClass *k = I2C_SLAVE_CLASS(klass);

    k->event = ts_event;
    k->recv = ts_recv;
    k->send = ts_send;
    dc->vmsd = &vmstate_tristar;
    device_class_set_legacy_reset(dc, ts_reset);
}

static const TypeInfo tristar_info = {
    .name          = TYPE_TRISTAR,
    .parent        = TYPE_I2C_SLAVE,
    .instance_size = sizeof(TriStarState),
    .instance_init = ts_init,
    .class_init    = ts_class_init,
};

static void tristar_register_types(void)
{
    type_register_static(&tristar_info);
}

type_init(tristar_register_types)
