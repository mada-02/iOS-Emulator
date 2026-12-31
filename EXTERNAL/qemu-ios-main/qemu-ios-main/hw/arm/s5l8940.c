/*
 * The Apple S5L8940X ("A5") boards, two Cortex-A9s: iPhone 4S (N94AP, -M iPhone-4S), iPad 2 (K93AP, -M iPad-2)
 * and, on the S5L8942X, the 2012 iPad 2 (K93AAP, -M iPad-2-2012), iPod touch 5 (N78AP, -M iPod-Touch-5G) and iPad mini
 * (P105AP, -M iPad-mini). The iPad 2s and iPad minis with a modem (K94AP and K95AP, -M iPad-2-GSM and -CDMA; P106AP and
 * P107AP, -M iPad-mini-GSM and -CDMA) are their Wi-Fi siblings with nothing answering for the modem.
 * What differs per board is its S5L8940Board; the rest of the file is the SoC.
 *
 * The kernel is entered directly, with no boot ROM or iBoot. A peripheral
 * address with no model falls into an unimplemented-device window that logs the
 * access (-d unimp) instead of faulting, so bring-up can see what the kernel
 * reaches for next.
 *
 * Boot input is a K48KBOOT bundle from tools/ios-prep (the format
 * hw/arm/ipad1.c takes for the A4 boards): a flat image of physical memory
 * (kernel, filled device tree, boot_args) followed by a 24-byte trailer
 * {char magic[8]; u32 load_pa, entry_pa, bootargs_pa, image_len}. It is
 * copied into DRAM on every reset and the CPU starts at entry_pa in ARM
 * state with the MMU off and r0 = bootargs_pa, as iBoot leaves it.
 *
 * Ported from iPhonEmu (https://github.com/kazin1898/iPhonEmu, GPL-2.0-or-later), where this machine
 * reached the home screen of iOS 6.1.3. This engine's version adds what the portable API needs: the
 * guest agent and pasteboard on the QEMU_CALL trap, s5l8940_press_button, the PMU's shutdown latch, and
 * a NAND overlay (s5l8940_iop's nand-overlay), so a prepared device stays read-only, and save states.
 * The console shows the panel as it scans out (the app turns the picture itself).
 */

#include "qemu/osdep.h"
#include "hw/arm/machines-qom.h"
#include "qapi/error.h"
#include "qemu/error-report.h"
#include "net/util.h"
#include "system/address-spaces.h"
#include "hw/core/boards.h"
#include "hw/core/irq.h"
#include "hw/core/sysbus.h"
#include "hw/core/qdev-properties.h"
#include "hw/misc/unimp.h"
#include "hw/arm/exynos4210.h"
#include "hw/arm/s5l8930.h"
#include "hw/arm/s5l8940.h"
#include "hw/arm/ipod_touch_cs42l58.h"
#include "hw/arm/ipod_touch_lis302dl.h"
#include "hw/arm/ipod_touch_lcd.h"
#include "hw/i2c/i2c.h"
#include "hw/arm/ipod_touch_usb_otg.h"
#include "hw/arm/ipod_touch_usb_phys.h"
#include "hw/arm/ipod_touch_mipi_dsi.h"
#include "hw/arm/ipod_touch_spi.h"
#include "hw/arm/bcm43xx_usb.h"
#include "hw/arm/ipod_touch_sdio.h"
#include "hw/usb/hcd-ehci.h"
#include "hw/usb/hcd-ohci.h"
#include "system/reset.h"
#include "system/system.h"
#include "target/arm/cpu.h"
#include "target/arm/cpregs.h"
#include "exec/cputlb.h"
#include "target/arm/arm-powerctl.h"
#include "hw/arm/guest-services/general.h"
#include "hw/arm/guest-services/gles.h"
#include "hw/arm/guest-package.h"
#include "hw/arm/guest-pasteboard.h"
#include "hw/arm/ipod-agent.h"
#include "hw/arm/ipod_touch_buttons.h"
#include "qemu/guest-random.h"
#include "migration/vmstate.h"
#include "ui/console.h"
#include "ui/input.h"
#include "qapi/visitor.h"
#include "chardev/char.h"
#include "trace.h"
#include "windows-memory.c.inc"

typedef struct S5L8940I2CDevice {
    uint8_t bus, addr;
    const char *type;
} S5L8940I2CDevice;

/* One A5 board: what its device tree has different from the others'. */
typedef struct S5L8940Board {
    const char *desc;
    uint8_t board_id;                    /* PMGR POWER_ID[23:16] */
    /*
     * /product product-id, which iBoot fills from its own code (each board's iBoot holds it). It's the device type
     * MobileGestalt compares: left zero, 7.x and later find no gyro, and iOS never turns (as ipad1.c says).
     */
    uint8_t product_id[20];
    S5L8940I2CDevice i2c[9];             /* in creation order (the snapshot's); the accelerometer before the gyro */
    const char *accel_dt, *gyro_dt;      /* their "orientation" in the DT (ios_dt_mount), and the compass's */
    const char *compass_dt;
    uint16_t accel_int[2];               /* the AP3DSH's INT1 and INT2 pins, as mt_atn below (0: the LIS331DLH's aren't modeled) */
    uint16_t gyro_int[2];                /* the gyro's INT1 and INT2 pins, as mt_atn below */
    uint16_t pmu_int;                    /* the PMU's interrupt pin, active low (0: 0x00d) */
    uint32_t pmu_gpio_levels;            /* the PMU's GPIO inputs that rest high */
    uint16_t tristar_int;                /* the Lightning connector's TriStar's interrupt pin */
    const MTSensorProfile *mt_profile;   /* the sensor the digitizer reports */
    bool touch_landscape;                /* a portrait digitizer under a panel that scans landscape */
    uint16_t mt_atn;                     /* the digitizer's interrupt, and the buttons that aren't on the same GPIO */
    uint16_t volup, voldown;             /* everywhere: port << 8 | pin (S5L8930_GPIO_PIN) */
    uint16_t ringer;                     /* the ring/silent switch (0: none) */
    uint16_t gauge_mah;                  /* the battery's, for the gas gauge on uart5 (0: none) */
    uint8_t console_uart;                /* the kernel's console, -serial (the DT's boot-console) */
    BCMSDIOChip wifi;                    /* the chip as AppleBCMWLAN matches it, but for its address (wifi-mac=) */
    bool cs42l81;                        /* the codec on spi2 and the speaker behind an MCA, not a CS42L63 on i2c0 */
    bool wifi_on_usb;                    /* on the EHCI's port 3 (HSIC), else an SDIO card */
    uint8_t wifi_reset;                  /* on USB (DT usb-ehci/wlan): the PMU's GPIO that resets it, and the pins */
    uint16_t wifi_host_ready, wifi_device_ready;
    uint16_t modem_ready;                /* DEVICE_READY of a modem on the USB host (DT hsic-baseband; 0: none there) */
    uint8_t silent_uarts;                /* a bit for each UART with nothing on it, besides uart0, 1 and 3 */
} S5L8940Board;

static const S5L8940Board s5l8940_n94 = {
    .desc = "iPhone 4S (N94AP, S5L8940X)",
    .board_id = 0x08,
    .product_id = { 0xc0, 0x79, 0xcf, 0x0f, 0x89, 0x3f, 0xe5, 0x1f, 0x5f, 0xe7,
                    0xe1, 0x9c, 0xe5, 0xa2, 0x4f, 0x81, 0xcd, 0x85, 0x4a, 0xeb },
    /*
     * The PMU driver's first read of the D1881 timing out on an unimplemented block was a kernel panic, and with the
     * bus there but empty it retried the read forever. The other parts reuse the A4 boards' models for the same chips
     * (the codec driver never checks its ID).
     */
    .i2c = {
        { 0, 0x74, TYPE_S5L8940_D1881 },     /* pmu,d1881 */
        { 0, 0x4a, TYPE_CS42L63 },            /* audio-control,cs42l63: a MAP register file */
        { 1, 0x49, TYPE_S5L8930_TSL2581 },    /* als,tsl2581 */
        { 1, 0x0d, TYPE_S5L8930_AK8975 },     /* compass,akm8975b */
        { 2, 0x19, TYPE_LIS302DL },           /* accelerometer,lis331dlh */
        { 2, 0x6a, TYPE_S5L8930_L3G4200D },   /* gyro,ap3gdl */
    },
    .accel_dt = "ff00000000ff00000000ff00",
    .gyro_dt = "ff00000000ff000000000100",
    .compass_dt = "ff000000000100000000ff00",
    .gyro_int = { 0x401, 0x400 },
    .mt_profile = &mt_profile_n94,
    .mt_atn = 0x205,
    .volup = 0x003, .voldown = 0x002, .ringer = 0x004,
    .gauge_mah = 1432,
    /* A BCM4330 B2: the module's strings (chip, then board) pick "N94 UNO3 - 4330b2 - Murata". */
    .wifi = {
        .manfid = 0x02d0, .prodid = 0x4330,
        .vers1 = { "s=B2", "P=N94 V=m" },
        .no_common_funce = true,
        .fw_version = "wl0: Oct  5 2012 17:36:03 version 5.90.100.5",
    },
    .wifi_on_usb = true,
    .wifi_reset = 0xa, .wifi_host_ready = 0x507, .wifi_device_ready = 0x307,
    .modem_ready = 0x201,
};

/* A BCM4329 C0: "K94 Second - 4329c0", the module all the iPad 2s share. */
#define IPAD2_WIFI { \
    .manfid = 0x02d0, .prodid = 0x4329,                                                             \
    .chipid = 0x00044329,                /* rev 4 = C0 (k93 10B329 0x80af8e46) */                   \
    .sdiod_base = 0x18011000,                                                                       \
    .vers1 = { "", "", "s=C0", "P=K94" },                                                           \
    .no_common_funce = true,                                                                        \
    .fw_version = "wl0: Oct 26 2012 00:32:16 version 4.221.122",   /* 10B329's 4329c0/second.bin */ \
}

/*
 * The parts of the 2011 iPad 2s, which differ only in the modem. Their prox,ad7147a (i2c1 0x2c) isn't modeled: nothing
 * answers, and its driver gives up.
 */
#define IPAD2_PARTS \
    .i2c = {                                                                                        \
        { 0, 0x3c, TYPE_S5L8940_D1946 },     /* pmu,d1946 */                                        \
        { 0, 0x4a, TYPE_CS42L63 },                                                                  \
        { 1, 0x0e, TYPE_S5L8930_AK8975 },                                                           \
        { 2, 0x19, TYPE_LIS302DL },                                                                 \
        { 2, 0x39, TYPE_S5L8930_TSL2581 },                                                          \
        { 2, 0x68, TYPE_S5L8930_L3G4200D },                                                         \
    },                                                                                              \
    .accel_dt = "00010000ff0000000000ff00",                                                         \
    .gyro_dt = "ff00000000ff000000000100",                                                          \
    .compass_dt = "00010000ff00000000000100",                                                       \
    .gyro_int = { 0x401, 0x201 },                                                                   \
    .pmu_gpio_levels = 1 << 0xe,             /* buttons/halleffect: high is no magnet, the cover open */\
    .mt_profile = &mt_profile_k93,                                                                  \
    .touch_landscape = true,                                                                        \
    .mt_atn = 0x205,                                                                                \
    .volup = 0x701, .voldown = 0x703, .ringer = 0x602,                                              \
    .gauge_mah = 6930,                                                                              \
    .wifi = IPAD2_WIFI

static const S5L8940Board s5l8940_k93 = {
    .desc = "iPad 2 Wi-Fi (K93AP, S5L8940X)",
    .board_id = 0x04,
    .product_id = { 0x83, 0x26, 0x39, 0x82, 0x0b, 0x5d, 0x5d, 0x92, 0xa6, 0x84,
                    0xbd, 0xc1, 0x5a, 0x97, 0x25, 0xc3, 0xe2, 0x9c, 0xc1, 0x3c },
    IPAD2_PARTS,
};

/* With a modem on spi2 and uart2, and a BCM4750 GPS on uart4. */
static const S5L8940Board s5l8940_k94 = {
    .desc = "iPad 2 GSM (K94AP, S5L8940X)",
    .board_id = 0x06,
    .product_id = { 0x58, 0x3c, 0xbc, 0xde, 0x7e, 0xf9, 0xb1, 0x98, 0x75, 0x93,
                    0x16, 0x27, 0x1b, 0x8f, 0xb0, 0x57, 0x2d, 0xc8, 0x8e, 0xda },
    IPAD2_PARTS,
    .silent_uarts = 1 << 2 | 1 << 4,
};

static const S5L8940Board s5l8940_k95 = {
    .desc = "iPad 2 CDMA (K95AP, S5L8940X)",
    .board_id = 0x02,
    .product_id = { 0xb4, 0x54, 0x0b, 0xea, 0x16, 0xad, 0xc7, 0x7e, 0x43, 0x8c,
                    0x32, 0xeb, 0x1b, 0xa4, 0x2f, 0x18, 0x34, 0x45, 0xcf, 0x0e },
    IPAD2_PARTS,
    .silent_uarts = 1 << 2 | 1 << 4,
};

/*
 * The 2012 iPad 2: the same board around an S5L8942X, a smaller A5. The kernel takes the new chip's DMA channels from
 * the device tree; what the machine sees is other pins, and the compass on i2c2 (there is no i2c1).
 */
static const S5L8940Board s5l8940_k93a = {
    .desc = "iPad 2 Wi-Fi, 2012 (K93AAP, S5L8942X)",
    .board_id = 0x06,
    .product_id = { 0xaf, 0x2b, 0x49, 0xb0, 0xe7, 0x43, 0xb4, 0x14, 0xec, 0x01,
                    0x9f, 0x21, 0xdd, 0xb8, 0x27, 0x1a, 0xef, 0x08, 0xcd, 0xad },
    .i2c = {
        { 0, 0x3c, TYPE_S5L8940_D1946 },
        { 0, 0x4a, TYPE_CS42L63 },
        { 2, 0x0e, TYPE_S5L8930_AK8975 },
        { 2, 0x19, TYPE_LIS302DL },
        { 2, 0x39, TYPE_S5L8930_TSL2581 },
        { 2, 0x68, TYPE_S5L8930_L3G4200D },
    },
    .accel_dt = "00010000ff0000000000ff00",
    .gyro_dt = "ff00000000ff000000000100",
    .compass_dt = "00010000ff00000000000100",
    .gyro_int = { 0x401, 0x201 },
    .pmu_gpio_levels = 1 << 0xe,
    .mt_profile = &mt_profile_k93,
    .touch_landscape = true,
    .mt_atn = 0x1003,
    .volup = 0x002, .voldown = 0x003, .ringer = 0x004,
    .gauge_mah = 6930,
    .wifi = IPAD2_WIFI,
};

/* A BCM4334 B3 ("N41/N78/P10x Heineken - 4334B3 - Murata"): 7.x and later no longer know the B2 Murata made. */
#define BCM4334_WIFI { \
    .manfid = 0x02d0, .prodid = 0x4334,                                                             \
    .vers1 = { "s=B3", "M=HEIN V=m" },                                                              \
    .no_common_funce = true,                                                                        \
    .fw_version = "wl0: Jan 25 2013 00:00:00 version 6.10.56.217",                                  \
}

/* The iPod touch 5: no gas gauge, no ring switch, no compass and no light sensor. */
static const S5L8940Board s5l8940_n78 = {
    .desc = "iPod touch 5G (N78AP, S5L8942X)",
    .board_id = 0x00,
    .product_id = { 0xe8, 0x83, 0x45, 0xeb, 0xe8, 0x63, 0x1f, 0xee, 0x00, 0xd4,
                    0x0e, 0xef, 0xdd, 0xde, 0x24, 0x91, 0x95, 0xe6, 0x7f, 0x1e },
    .i2c = {
        { 0, 0x74, TYPE_S5L8940_D1881 },
        { 0, 0x1a, TYPE_TRISTAR },
        { 0, 0x40, TYPE_CS35L19 },            /* the speaker's amplifier */
        { 2, 0x1d, TYPE_AP3DSH },
        { 2, 0x6a, TYPE_S5L8930_L3G4200D },
    },
    .accel_dt = "000100000100000000000100",
    .gyro_dt = "0100000000ff00000000ff00",
    .accel_int = { 0x706, 0x404 },
    .gyro_int = { 0x401, 0x705 },
    .tristar_int = 0x204,
    .mt_profile = &mt_profile_n78,
    .mt_atn = 0x205,
    .volup = 0x002, .voldown = 0x003,
    .console_uart = 1,
    .cs42l81 = true,
    .wifi = BCM4334_WIFI,
    .wifi_on_usb = true,
    .wifi_reset = 0xa, .wifi_host_ready = 0x100, .wifi_device_ready = 0x101,
};

/* The parts of the iPad minis, which differ only in the modem: the iPad 2's PMU and panel size, the iPod touch 5's others. */
#define IPAD_MINI_PARTS \
    .i2c = {                                                                                        \
        { 0, 0x3c, TYPE_S5L8940_D1946 },                                                            \
        { 0, 0x1a, TYPE_TRISTAR },                                                                  \
        { 0, 0x40, TYPE_CS35L19 },            /* an amplifier for each speaker */                   \
        { 0, 0x41, TYPE_CS35L19 },                                                                  \
        { 1, 0x0c, TYPE_S5L8930_AK8963 },                                                           \
        { 2, 0x1d, TYPE_AP3DSH },                                                                   \
        { 2, 0x39, TYPE_S5L8930_TSL2581 },                                                          \
        { 2, 0x6a, TYPE_S5L8930_L3G4200D },                                                         \
    },                                                                                              \
    .accel_dt = "ff00000000ff00000000ff00",                                                         \
    .gyro_dt = "00ff00000100000000000100",                                                          \
    .compass_dt = "ff00000000ff000000000100",                                                       \
    .accel_int = { 0x706, 0x400 },                                                                  \
    .gyro_int = { 0x401, 0x705 },                                                                   \
    .pmu_int = 0x203,                                                                               \
    .tristar_int = 0xa06,                                                                           \
    .pmu_gpio_levels = 1 << 0xc | 1 << 0xd,  /* two hall effect sensors for the cover */            \
    .mt_profile = &mt_profile_p105,                                                                 \
    .touch_landscape = true,                                                                        \
    .mt_atn = 0x206,                                                                                \
    .volup = 0x002, .voldown = 0x003, .ringer = 0x004,                                              \
    .gauge_mah = 4440,                                                                              \
    .cs42l81 = true,                                                                                \
    .wifi = BCM4334_WIFI,                                                                           \
    .wifi_on_usb = true,                                                                            \
    .wifi_reset = 0x3, .wifi_host_ready = 0x602, .wifi_device_ready = 0x603

static const S5L8940Board s5l8940_p105 = {
    .desc = "iPad mini Wi-Fi (P105AP, S5L8942X)",
    .board_id = 0x0a,
    .product_id = { 0x73, 0xcc, 0x85, 0x00, 0x6f, 0x23, 0xad, 0x68, 0x21, 0xeb,
                    0xe3, 0x50, 0x1c, 0x86, 0x5c, 0xad, 0x4c, 0x7d, 0x7c, 0x31 },
    IPAD_MINI_PARTS,
};

/* With a modem on the USB host, as the 4S's, and its debug port on uart4. */
static const S5L8940Board s5l8940_p106 = {
    .desc = "iPad mini GSM (P106AP, S5L8942X)",
    .board_id = 0x0c,
    .product_id = { 0x4a, 0xfb, 0x2c, 0xf1, 0x54, 0xfb, 0x86, 0xbe, 0x3f, 0x2d,
                    0x69, 0x96, 0x8d, 0x15, 0x76, 0x07, 0x6a, 0x41, 0xfa, 0xb7 },
    IPAD_MINI_PARTS,
    .modem_ready = 0x300,
    .silent_uarts = 1 << 4,
};

static const S5L8940Board s5l8940_p107 = {
    .desc = "iPad mini CDMA (P107AP, S5L8942X)",
    .board_id = 0x0e,
    .product_id = { 0xb1, 0x56, 0x83, 0x69, 0xc1, 0x3d, 0x5a, 0xc1, 0xbd, 0xc6,
                    0x69, 0xa2, 0x1d, 0xc8, 0x5d, 0xb7, 0x0c, 0x21, 0xab, 0xd3 },
    IPAD_MINI_PARTS,
    .modem_ready = 0x300,
    .silent_uarts = 1 << 4,
};

#define TYPE_S5L8940_MACHINE "s5l8940-machine"
#define S5L8940_MAX_CPUS 2                   /* the A5's two Cortex-A9s (DT cpus/cpu0, cpu1) */
OBJECT_DECLARE_TYPE(S5L8940MachineState, S5L8940MachineClass, S5L8940_MACHINE)

struct S5L8940MachineClass {
    MachineClass parent;
    const S5L8940Board *board;
};

struct S5L8940MachineState {
    MachineState parent;
    const S5L8940Board *board;
    ARMCPU *cpu;                         /* cpu0, the boot core */
    ARMCPU *cpus[S5L8940_MAX_CPUS];
    bool left_smp[S5L8940_MAX_CPUS];    /* ACTLR.SMP is clear (s5l8940_tlbiall_write); not saved: clear flushes once too often */
    MemoryRegion dram;
    MemoryRegion dram_lo;                /* DRAM's first page at PA 0 (the kernel's reset-vector page) */
    MemoryRegion usb_sram;
    DeviceState *aic;
    DeviceState *pmgr;
    DeviceState *gpio;
    DeviceState *display;                /* the display pipe, CLCD, RGBOUT, TV-out (hw/arm/s5l8930_display.c) */
    synopsys_usb_state *usb_otg;
    MemoryRegion sac;                    /* the panel's adaptive clocking block (s5l8940_sac_ops) */
    uint32_t sac_regs[0x40];
    struct S5L8940RegFile *dwi, *pl310_cif, *armio[2];
    Chardev *gauge;                      /* the bq27540 on uart5's HDQ line (s5l8930_hdq.c) */
    Object *pmu;                         /* the PMU (its vbat-mv follows battery-level; its button events) */
    int battery_level;                   /* %, battery-level property */
    bool ring_silent;                    /* ring-switch: the side switch at silent (default off: ring) */
    uint32_t backlight_level;            /* the panel backlight's 11-bit level, as the DWI last sent it */
    IPodTouchMultitouchState *mt;        /* the digitizer on spi1 */
    LIS302DLState *accel;                /* the accelerometer: the device's orientation (Cmd/Ctrl+Left/Right) */
    bool kbd_cmd, kbd_shift, kbd_ctrl;
    int kbd_btn_held[Q_KEY_CODE__MAX];   /* qcode -> 1 + button pin */
    int mtt_x[MT_MAX_FINGERS], mtt_y[MT_MAX_FINGERS];
    bool mtt_seen[MT_MAX_FINGERS];
    char *kboot_path;
    char *nand_path;                     /* nand=: the PPN page store directory (tools/ios-prep nand) */
    char *nand_overlay;                  /* nand-overlay=: where the guest's writes go (nand= stays read-only) */
    uint8_t wifi_mac[6];                 /* the Wi-Fi chip's own address (wifi-mac=) */
    char *usb_tcp_addr;                  /* usb-tcp-addr=: the host bridge (tools/dev/usbmux_bridge.py) */
    GuestPackage pkg;                    /* the GL front end's hello, guest packages (hw/arm/guest-package.c) */
    GuestPasteboard pb;                  /* hw/arm/guest-pasteboard.c */
    IPodAgent *agent;                    /* hw/arm/ipod-agent.c: it_agent, as on the A4 boards */

};

static void s5l8940_battery_update(S5L8940MachineState *s);

#define KBOOT_MAGIC "K48KBOOT"
#define KBOOT_TRAILER_LEN 24
#define KBOOT_SEGMENT_LEN 20

static qemu_irq s5l8940_irq(S5L8940MachineState *s, int irq)
{
    return qdev_get_gpio_in(s->aic, irq);
}

/*
 * chosen/random-seed in the bundle's device tree: 64 bytes iBoot fills anew on every boot. xnu-2784 (8.x)
 * on panics on zeros ("EntropyData needed 64 bytes, but got 0"). A property is its name in 32 bytes, its
 * length and its value.
 */
static void s5l8940_fill_random_seed(char *image, uint32_t len)
{
    static const char name[32] = "random-seed";
    const uint32_t size = 64;

    for (char *p = image; (p = (char *)memmem(p, image + len - p, name, sizeof(name))) != NULL; p += sizeof(name)) {
        if (p + sizeof(name) + 4 + size <= image + len &&
            (ldl_le_p(p + sizeof(name)) & 0x7fffffff) == size) {
            qemu_guest_getrandom_nofail(p + sizeof(name) + 4, size);
            return;
        }
    }
}

/*
 * Stage the kboot bundle and point the CPU at it. Done on every reset, as
 * ipad1.c does: iOS writes over the memory the bundle occupies, so a reset
 * that did not re-stage it would resume into junk.
 */
static void s5l8940_cpu_reset(void *opaque)
{
    S5L8940MachineState *s = S5L8940_MACHINE(opaque);
    CPUState *cs = CPU(s->cpu);
    g_autofree char *data = NULL;
    g_autoptr(GError) gerr = NULL;
    gsize size;
    const uint8_t *trailer;
    uint32_t load_pa, entry_pa, bootargs_pa, image_len;

    for (int i = 0; i < S5L8940_MAX_CPUS; i++) {
        if (s->cpus[i]) {
            cpu_reset(CPU(s->cpus[i]));      /* cpu1 comes out of reset powered off */
        }
    }
    /* A reboot sends no GL teardown for its old processes. */
    gles_host_reset();
    guest_pkg_reset(&s->pkg);
    ipod_agent_reset(s->agent);

    if (!g_file_get_contents(s->kboot_path, &data, &size, &gerr)) {
        error_report("s5l8940: cannot read kboot bundle '%s': %s", s->kboot_path, gerr->message);
        exit(1);
    }
    if (size < KBOOT_TRAILER_LEN ||
        memcmp(data + size - KBOOT_TRAILER_LEN, KBOOT_MAGIC, 8) != 0) {
        error_report("s5l8940: '%s' is not a K48KBOOT bundle", s->kboot_path);
        exit(1);
    }
    trailer = (const uint8_t *)data + size - KBOOT_TRAILER_LEN;
    load_pa = ldl_le_p(trailer + 8);
    entry_pa = ldl_le_p(trailer + 12);
    bootargs_pa = ldl_le_p(trailer + 16);
    image_len = ldl_le_p(trailer + 20);

    if (image_len > size - KBOOT_TRAILER_LEN ||
        load_pa < S5L8940_DRAM_BASE ||
        (uint64_t)load_pa + image_len > S5L8940_DRAM_BASE + S5L8940_DRAM_SIZE) {
        error_report("s5l8940: kboot bundle does not fit in DRAM (load 0x%x len 0x%x)",
                     load_pa, image_len);
        exit(1);
    }
    s5l8940_fill_random_seed(data, image_len);
    a4_dt_edit((uint8_t *)data, image_len, load_pa, bootargs_pa,
               &(A4DTEdit){ "product", "product-id", s->board->product_id, sizeof(s->board->product_id) });
    if (address_space_write(&address_space_memory, load_pa,
                            MEMTXATTRS_UNSPECIFIED, data, image_len) != MEMTX_OK) {
        error_report("s5l8940: cannot stage kboot bundle at 0x%x", load_pa);
        exit(1);
    }
    for (gsize off = image_len; off + KBOOT_SEGMENT_LEN <= size - KBOOT_TRAILER_LEN;) {
        const uint8_t *seg = (const uint8_t *)data + off;
        uint32_t pa = ldl_le_p(seg + 8), len = ldl_le_p(seg + 12);
        bool zero = ldl_le_p(seg + 16) & 1;

        off += KBOOT_SEGMENT_LEN + (zero ? 0 : len);
        if (memcmp(seg, "K48SEG\0\0", 8) != 0 || off > size - KBOOT_TRAILER_LEN) {
            error_report("s5l8940: malformed segment in kboot bundle");
            exit(1);
        }
        if (zero) {
            address_space_set(&address_space_memory, pa, 0, len, MEMTXATTRS_UNSPECIFIED);
        } else {
            address_space_write(&address_space_memory, pa, MEMTXATTRS_UNSPECIFIED,
                                seg + KBOOT_SEGMENT_LEN, len);
        }
    }

    /* cpu_reset leaves us in SVC mode, IRQ/FIQ masked, MMU and caches off. */
    s->cpu->env.regs[0] = bootargs_pa;
    cpu_set_pc(cs, entry_pa);
}

/*
 * The framebuffer iBoot would have left lit, from the bundle's boot_args
 * (Video: base, display, rowbytes, width, height, depth at +20): the display
 * model scans it out from reset, so AppleH4PCLCD finds the pipe programmed.
 * tools/ios-prep puts it at the top of DRAM under pram (0x9f700000, 640x960).
 */
static bool s5l8940_kboot_video(const char *path, uint32_t *base, uint32_t *width, uint32_t *height)
{
    g_autofree char *data = NULL;
    gsize size;
    const uint8_t *trailer, *args;
    uint32_t load_pa, bootargs_pa, image_len;

    if (!g_file_get_contents(path, &data, &size, NULL) || size < KBOOT_TRAILER_LEN ||
        memcmp(data + size - KBOOT_TRAILER_LEN, KBOOT_MAGIC, 8) != 0) {
        return false;
    }
    trailer = (const uint8_t *)data + size - KBOOT_TRAILER_LEN;
    load_pa = ldl_le_p(trailer + 8);
    bootargs_pa = ldl_le_p(trailer + 16);
    image_len = ldl_le_p(trailer + 20);
    if (bootargs_pa < load_pa || bootargs_pa - load_pa + 44 > image_len) {
        return false;
    }
    args = (const uint8_t *)data + (bootargs_pa - load_pa);
    *base = ldl_le_p(args + 20);
    *width = ldl_le_p(args + 32);
    *height = ldl_le_p(args + 36);
    return *base != 0 && *width != 0 && *height != 0;
}

/*
 * Touch from the host, as ipad1.c does it for the A4 boards: the QEMU pointer (absolute,
 * 0..32767 over the console, the panel as it scans) is finger 0, the left button pressing
 * it; "mtt" events (the portable API's touches) carry up to five fingers. The digitizer is
 * portrait and its y runs bottom-up, whichever way the panel scans.
 */
static void s5l8940_map_touch(S5L8940MachineState *s, int x, int y, float *fx, float *fy)
{
    bool turned = s->board->touch_landscape;

    *fx = turned ? 1.0f - y / 32768.0f : x / 32768.0f;
    *fy = 1.0f - (turned ? x : y) / 32768.0f;
}

static void s5l8940_mouse_event(void *opaque, int x, int y, int z, int buttons)
{
    S5L8940MachineState *s = opaque;
    IPodTouchMultitouchState *mt = s->mt;

    s5l8940_map_touch(s, x, y, &mt->touch_x, &mt->touch_y);
    if (buttons && !mt->touch_down) {
        ipod_touch_multitouch_on_touch(mt);
    } else if (!buttons && mt->touch_down) {
        ipod_touch_multitouch_on_release(mt);
    } else if (buttons) {
        ipod_touch_multitouch_on_motion(mt);
    }
}

static void s5l8940_mtt_event(DeviceState *dev, QemuConsole *src, InputEvent *evt)
{
    S5L8940MachineState *s = S5L8940_MACHINE(qdev_get_machine());
    InputMultiTouchEvent *mtt = evt->u.mtt.data;
    int slot = mtt->slot;
    float fx, fy;
    bool down;

    if (slot < 0 || slot >= MT_MAX_FINGERS) {
        return;
    }
    switch (mtt->type) {
    case INPUT_MULTI_TOUCH_TYPE_DATA:
        if (mtt->axis == INPUT_AXIS_X) {
            s->mtt_x[slot] = mtt->value;
        } else {
            s->mtt_y[slot] = mtt->value;
        }
        s->mtt_seen[slot] = true;
        return;
    case INPUT_MULTI_TOUCH_TYPE_BEGIN:
    case INPUT_MULTI_TOUCH_TYPE_UPDATE:
    case INPUT_MULTI_TOUCH_TYPE_END:
    case INPUT_MULTI_TOUCH_TYPE_CANCEL:
        if (!s->mtt_seen[slot]) {
            return;
        }
        down = mtt->type == INPUT_MULTI_TOUCH_TYPE_BEGIN ||
               mtt->type == INPUT_MULTI_TOUCH_TYPE_UPDATE;
        s5l8940_map_touch(s, s->mtt_x[slot], s->mtt_y[slot], &fx, &fy);
        ipod_touch_multitouch_set_finger(s->mt, slot, fx, fy, down);
        if (!down) {
            s->mtt_seen[slot] = false;
        }
        return;
    default:
        return;
    }
}

static const QemuInputHandler s5l8940_mtt_handler = {
    .name  = "A5 Multitouch",
    .mask  = INPUT_EVENT_MASK_MTT,
    .event = s5l8940_mtt_event,
};

/*
 * The buttons node's GPIO inputs (AppleM68Buttons): menu 0, hold 1, the volume and ring/silent ones where the
 * board has them, active low, resting high in the GPIO model. Host keys as on the A4 boards:
 * Cmd+Shift+H home, Cmd+L hold/power, Cmd+- and Cmd+= volume; Home, End, Page Down and
 * Page Up do the same without a modifier (the Windows key rarely reaches the SDL window),
 * so the monitor's sendkey works too. A key that pressed a button always releases it. Cmd+M
 * flips the ring/silent switch; Cmd+Left and Cmd+Right (or Ctrl+) turn the device a quarter turn
 * counterclockwise or clockwise (the accelerometer's orientation; the window turns with it).
 */
static void s5l8940_set_button(S5L8940MachineState *s, int pin, bool down)
{
    qemu_set_irq(qdev_get_gpio_in(s->gpio, pin), !down);
    /* the PMU sees Home and power too: its wake events (s5l8940_pmu.c) */
    if (s->pmu && (pin == S5L8940_GPIO_BTN_MENU || pin == S5L8940_GPIO_BTN_HOLD)) {
        qemu_set_irq(qdev_get_gpio_in_named(DEVICE(s->pmu), "button", pin == S5L8940_GPIO_BTN_HOLD), down);
    }
}

/*
 * The ring/silent switch (buttons/ringerab, flags 0: low = silent, where the iPhone 4's is
 * high-active with flags 0x100) is a switch, not a button: it rests where it was put. The
 * ring-switch property sets it (QMP qom-set, also at run time) and Cmd+M flips it.
 */
static void s5l8940_apply_ring_switch(S5L8940MachineState *s)
{
    if (s->gpio && s->board->ringer) {
        s5l8930_gpio_set_rest_level(s->gpio, S5L8930_GPIO_PIN(s->board->ringer), !s->ring_silent);
    }
}

static void s5l8940_kbd_event(DeviceState *dev, QemuConsole *src, InputEvent *evt)
{
    S5L8940MachineState *s = S5L8940_MACHINE(qdev_get_machine());
    int q = qemu_input_key_value_to_qcode(evt->u.key.data->key);
    bool down = evt->u.key.data->down;
    int pin = -1;

    switch (q) {
    case Q_KEY_CODE_META_L:
    case Q_KEY_CODE_META_R:
        s->kbd_cmd = down;
        return;
    case Q_KEY_CODE_SHIFT:
    case Q_KEY_CODE_SHIFT_R:
        s->kbd_shift = down;
        return;
    case Q_KEY_CODE_CTRL:
    case Q_KEY_CODE_CTRL_R:
        s->kbd_ctrl = down;
        return;
    default:
        break;
    }
    if (down && (s->kbd_cmd || s->kbd_ctrl) && (q == Q_KEY_CODE_LEFT || q == Q_KEY_CODE_RIGHT) && s->accel) {
        /* UIDeviceOrientation, clockwise: portrait 1, landscape right 4, upside down 2, landscape left 3 */
        static const uint32_t cw[] = { 1, 4, 2, 3 };
        unsigned i = 0;

        while (i < 4 && cw[i] != s->accel->orientation) {
            i++;
        }
        i = i == 4 ? 0 : (i + (q == Q_KEY_CODE_RIGHT ? 1 : 3)) % 4;
        lis302dl_apply_orientation(s->accel, cw[i]);
        return;
    }
    if (q < 0 || q >= Q_KEY_CODE__MAX) {
        return;
    }
    if (!down && s->kbd_btn_held[q]) {
        pin = s->kbd_btn_held[q] - 1;
    } else if (down && s->kbd_cmd) {
        switch (q) {
        case Q_KEY_CODE_L:     pin = S5L8940_GPIO_BTN_HOLD; break;
        case Q_KEY_CODE_H:     if (s->kbd_shift) pin = S5L8940_GPIO_BTN_MENU; break;
        case Q_KEY_CODE_MINUS: pin = S5L8930_GPIO_PIN(s->board->voldown); break;
        case Q_KEY_CODE_EQUAL: pin = S5L8930_GPIO_PIN(s->board->volup); break;
        case Q_KEY_CODE_M:
            s->ring_silent = !s->ring_silent;
            s5l8940_apply_ring_switch(s);
            return;
        default: break;
        }
    } else if (down) {
        switch (q) {
        case Q_KEY_CODE_HOME:  pin = S5L8940_GPIO_BTN_MENU; break;
        case Q_KEY_CODE_END:   pin = S5L8940_GPIO_BTN_HOLD; break;
        case Q_KEY_CODE_PGDN:  pin = S5L8930_GPIO_PIN(s->board->voldown); break;
        case Q_KEY_CODE_PGUP:  pin = S5L8930_GPIO_PIN(s->board->volup); break;
        default: break;
        }
    }
    if (pin < 0) {
        return;
    }
    s->kbd_btn_held[q] = down ? pin + 1 : 0;
    s5l8940_set_button(s, pin, down);
}

/* The A5 boards' buttons for the portable API (ipod_touch_buttons.h); no-op on other machines. */
void s5l8940_press_button(IPodTouchButton button, bool down)
{
    S5L8940MachineState *s = (S5L8940MachineState *)object_dynamic_cast(OBJECT(qdev_get_machine()), TYPE_S5L8940_MACHINE);

    if (!s) {
        return;
    }
    switch (button) {
    case IPOD_TOUCH_BUTTON_HOME:    s5l8940_set_button(s, S5L8940_GPIO_BTN_MENU, down); break;
    case IPOD_TOUCH_BUTTON_POWER:   s5l8940_set_button(s, S5L8940_GPIO_BTN_HOLD, down); break;
    case IPOD_TOUCH_BUTTON_VOLUP:   s5l8940_set_button(s, S5L8930_GPIO_PIN(s->board->volup), down); break;
    case IPOD_TOUCH_BUTTON_VOLDOWN: s5l8940_set_button(s, S5L8930_GPIO_PIN(s->board->voldown), down); break;
    default: break;
    }
}

static const QemuInputHandler s5l8940_kbd_handler = {
    .name  = "A5 Buttons",
    .mask  = INPUT_EVENT_MASK_KEY,
    .event = s5l8940_kbd_event,
};

/* dart-nrt's translation for its clients, in the two orders their models take. */
static hwaddr s5l8940_dart_nrt_scaler_xlate(void *dart, uint32_t va, unsigned sid)
{
    return s5l8930_dart_dev_xlate(dart, sid, va);
}

static hwaddr s5l8940_dart_nrt_jpeg_xlate(void *dart, unsigned sid, uint32_t va)
{
    return s5l8930_dart_dev_xlate(dart, sid, va);
}

/*
 * The panel's slow adaptive clocking block (mipi-dsim reg[1], 0x3F110000, sac-version 1; the
 * sacm node's "saca" function 'lcd0'). AppleSamsungMIPIDSIController and the sacm manager write
 * +0x24/+0x20 (the clock step) and +0x00 <- 0x10000001, then spin with no timeout until +0x00
 * bit 8 (ready) reads set before writing 0x10000003. The first boot finds the link as iBoot
 * left it and never waits; every panel power-on after an auto-lock does, and on the unimplemented
 * window it hung the kernel with the LCD on and the screen black. A register file whose +0x00
 * always reads ready.
 */
#define S5L8940_SAC_READY 0x100

static uint64_t s5l8940_sac_read(void *opaque, hwaddr addr, unsigned size)
{
    uint32_t *regs = opaque;

    return regs[addr >> 2] | (addr == 0 ? S5L8940_SAC_READY : 0);
}

static void s5l8940_sac_write(void *opaque, hwaddr addr, uint64_t val, unsigned size)
{
    uint32_t *regs = opaque;

    regs[addr >> 2] = val;
}

/*
 * Blocks the kernel only configures, as register files that read back what was written, with
 * the bits a driver polls for "done" reading clear (the operation is over at once):
 *
 * - dwi (0x3F700000, dwi,s5l8940x; AppleS5L8940XDWI, the PMU's buck control by single-wire
 *   interface, "using DWI for BUCK changes"): three channels with their control word at +0x10,
 *   +0x20 and +0x40 (0x71 starts a transfer, bit 0 busy, polled with a deadline and a panic) and
 *   their data at +0x14, +0x24/+0x30 and +0x44; +0x00, +0x04 and +0x50 are timing set at start.
 *   The model does not forward the buck settings to the PMU.
 * - The PL310's second window (pl310 reg[1], 0x3FD00000, 0x2000: AppleS5L8940XPL310's "cif"):
 *   0x1020 <- 1 and 0x1120 <- 0x80000100 at start.
 * - arm-io's own reg (0x3FB00000 and 0x3FC00000, 0x1000 each; AppleS5L8940XIO): the two fabrics'
 *   bus timeout (+0x04 <- the DT's bus-timeout 0x7fffff, then 0x01000000) and PIO error reporting
 *   (+0x18 <- 1, +0x1c <- 3); no error is ever latched. iOS 5 keeps the top byte of +0x04 as it is,
 *   reading it alone (9B206: ldrb at +7), so the blocks take byte and halfword accesses too.
 */
typedef struct S5L8940RegFile {
    MemoryRegion mr;
    uint32_t done_mask[6];               /* {offset, bits that read 0} pairs, offset 0 ends */
    uint32_t nregs;
    uint32_t *regs;
} S5L8940RegFile;

static const VMStateDescription vmstate_s5l8940_regfile = {
    .name = "s5l8940.regfile",
    .version_id = 1,
    .minimum_version_id = 1,
    .fields = (const VMStateField[]) {
        VMSTATE_VARRAY_UINT32(regs, S5L8940RegFile, nregs, 0, vmstate_info_uint32, uint32_t),
        VMSTATE_END_OF_LIST()
    }
};

static uint64_t s5l8940_regfile_read(void *opaque, hwaddr addr, unsigned size)
{
    S5L8940RegFile *r = opaque;
    uint32_t val = r->regs[addr >> 2];

    for (unsigned i = 0; i + 1 < ARRAY_SIZE(r->done_mask) && r->done_mask[i]; i += 2) {
        if ((addr & ~3) == r->done_mask[i]) {
            val &= ~r->done_mask[i + 1];
        }
    }
    return extract32(val, (addr & 3) * 8, size * 8);
}

static void s5l8940_regfile_write(void *opaque, hwaddr addr, uint64_t val, unsigned size)
{
    S5L8940RegFile *r = opaque;
    uint32_t *reg = &r->regs[addr >> 2];

    *reg = deposit32(*reg, (addr & 3) * 8, size * 8, val);
}

static const MemoryRegionOps s5l8940_regfile_ops = {
    .read = s5l8940_regfile_read,
    .write = s5l8940_regfile_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 1,
    .valid.max_access_size = 4,
};

/*
 * The DWI's three channels: control at +0x10, +0x20, +0x40, data at +0x14, +0x24 (and +0x30), +0x44.
 * Channels 0 (synchronous) and 2 carry the backlight (the DT's backlight_update function on the dwi):
 * AppleS5L8940XDWI sends the 11-bit level as 0x20000000 | (level & 3) << 9 | level >> 2, or as
 * 0xa0000000 | level (10B329 0x80cca770). The panel shows it (s5l8930_display_set_backlight): 0x7a5
 * at boot, 0x1f7 at the slider's low end with auto-brightness on.
 */
static void s5l8940_dwi_write(void *opaque, hwaddr addr, uint64_t val, unsigned size)
{
    S5L8940RegFile *r = opaque;
    S5L8940MachineState *s = S5L8940_MACHINE(qdev_get_machine());
    uint32_t w;

    s5l8940_regfile_write(opaque, addr, val, size);
    if (addr != 0x10 && addr != 0x20 && addr != 0x40) {
        return;
    }
    w = r->regs[(addr + 4) >> 2];
    trace_s5l8940_dwi(addr == 0x10 ? 0 : addr == 0x20 ? 1 : 2, val, w, addr == 0x20 ? r->regs[0x30 >> 2] : 0);
    if (addr != 0x20 && val == 0x71 && (w >> 28 == 0x2 || w >> 28 == 0xa)) {
        s->backlight_level = w >> 28 == 0xa ? w & 0x7ff : (w & 0x1ff) << 2 | ((w >> 9) & 3);
        if (s->display) {
            s5l8930_display_set_backlight(s->display, (s->backlight_level * 255 + 0x3ff) / 0x7ff);
        }
    }
}

static const MemoryRegionOps s5l8940_dwi_ops = {
    .read = s5l8940_regfile_read,
    .write = s5l8940_dwi_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 4,
    .valid.max_access_size = 4,
};

static S5L8940RegFile *s5l8940_regfile(S5L8940MachineState *s, const char *name, hwaddr base, uint32_t size,
                               const uint32_t *done, unsigned ndone)
{
    S5L8940RegFile *r = g_new0(S5L8940RegFile, 1);

    r->nregs = size / 4;
    r->regs = g_new0(uint32_t, r->nregs);

    memcpy(r->done_mask, done, MIN(ndone, ARRAY_SIZE(r->done_mask)) * sizeof(uint32_t));
    memory_region_init_io(&r->mr, OBJECT(s), strcmp(name, "s5l8940.dwi") ? &s5l8940_regfile_ops : &s5l8940_dwi_ops, r,
                          name, size);
    memory_region_add_subregion(get_system_memory(), base, &r->mr);
    vmstate_register_any(NULL, &vmstate_s5l8940_regfile, r);
    return r;
}

static const MemoryRegionOps s5l8940_sac_ops = {
    .read = s5l8940_sac_read,
    .write = s5l8940_sac_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 4,
    .valid.max_access_size = 4,
};

/*
 * The guest-services trap (mcr p15,3,Rn,c15,c15,0), as on the A4 boards (ipad1.c): GLES (the front
 * end, contrib/gles-public, run by hw/arm/gles-host.c on its own GL thread), the pasteboard, guest
 * packages (hw/arm/guest-package.c) and the guest agent (it_agent: the shell, typing, the clock).
 */
static int s5l8940_agent_copy(void *opaque, uint32_t address, uint8_t *data, size_t length, bool write)
{
    if (length && length - 1 > UINT32_MAX - address) {
        return -1;
    }
    return cpu_memory_rw_debug(opaque, address, data, length, write);
}

static void s5l8940_qemu_call(CPUARMState *env, const ARMCPRegInfo *ri, uint64_t value)
{
    CPUState *cs = env_cpu(env);
    S5L8940MachineState *s = S5L8940_MACHINE(qdev_get_machine());
    qemu_call_t q;
    int32_t err = 0;
    bool bql;

    if (qemu_call_rw(cs, value, &q, false)) {
        return;
    }
    bql = qemu_call_needs_bql(&q) && !bql_locked();
    if (bql) {
        bql_lock();
    }
    switch (q.call_number) {
    case QC_GLES:
        q.retval = qc_handle_gles(cs, &q.args.gles);
        break;
    case QC_GLES_PING:
        q.retval = QC_GLES_PING_MAGIC;
        break;
    case QC_AG_HELLO:
    case QC_AG_POLL:
    case QC_AG_READ:
    case QC_AG_WRITE:
    case QC_AG_DONE:
    case QC_AG_HOSTTIME:
    case QC_UI_POLL:
    case QC_UI_READ:
    case QC_UI_WRITE:
    case QC_UI_DONE:
    case QC_AG_UI_ROUTE: {
        uint64_t candidate = 0;
        if (q.call_number == QC_AG_HELLO || q.call_number == QC_AG_UI_ROUTE) {
            qemu_guest_getrandom_nofail(&candidate, sizeof(candidate));
        }
        q.retval = ipod_agent_call(s->agent, q.call_number, q.args.ag.token, q.args.ag.buffer_guest_ptr,
                                   q.args.ag.offset, q.args.ag.length, qemu_clock_get_ms(QEMU_CLOCK_REALTIME),
                                   candidate, s5l8940_agent_copy, cs);
        err = q.retval < 0 ? EINVAL : 0;
        break;
    }
    default:
        if (!guest_pb_call(&s->pb, cs, &q, &err) && !guest_pkg_call(&s->pkg, cs, &q, &err)) {
            goto out;
        }
    }
    q.error = err;
    qemu_call_rw(cs, value, &q, true);
out:
    if (bql) {
        bql_unlock();
    }
}

/*
 * An idle core leaves the coherent cluster: iOS clears ACTLR.SMP before its WFI and, as other cores' TLB broadcasts
 * don't reach it there, flushes its whole TLB on waking. That is ~250 times a second on each core, and here every one
 * cost the translations and the jump cache of all that ran before. An emulated core gets the broadcasts whatever the
 * bit says, so a flush with it clear has nothing to drop. With the MMU off (a core that starts) it is done all the same.
 */
#define ACTLR_SMP (1u << 6)

static bool *s5l8940_left_smp(CPUARMState *env)
{
    return &S5L8940_MACHINE(qdev_get_machine())->left_smp[env_cpu(env)->cpu_index];
}

static uint64_t s5l8940_actlr_read(CPUARMState *env, const ARMCPRegInfo *ri)
{
    return *s5l8940_left_smp(env) ? 0 : ACTLR_SMP;
}

static void s5l8940_actlr_write(CPUARMState *env, const ARMCPRegInfo *ri, uint64_t value)
{
    *s5l8940_left_smp(env) = !(value & ACTLR_SMP);
}

static void s5l8940_actlr_reset(CPUARMState *env, const ARMCPRegInfo *ri)
{
    *s5l8940_left_smp(env) = false;
}

static void s5l8940_tlbiall_write(CPUARMState *env, const ARMCPRegInfo *ri, uint64_t value)
{
    if (!*s5l8940_left_smp(env) || !(arm_sctlr(env, 1) & SCTLR_M)) {
        tlb_flush(env_cpu(env));
    }
}

static const ARMCPRegInfo s5l8940_cp_reginfo[] = {
    { .name = "ACTLR_A5", .cp = 15, .opc1 = 0, .crn = 1, .crm = 0, .opc2 = 1,
      .access = PL1_RW, .state = ARM_CP_STATE_AA32, .type = ARM_CP_NO_RAW | ARM_CP_OVERRIDE,
      .readfn = s5l8940_actlr_read, .writefn = s5l8940_actlr_write, .resetfn = s5l8940_actlr_reset },
    { .name = "TLBIALL_A5", .cp = 15, .opc1 = 0, .crn = 8, .crm = 7, .opc2 = 0,
      .access = PL1_W, .state = ARM_CP_STATE_AA32, .type = ARM_CP_NO_RAW | ARM_CP_OVERRIDE,
      .writefn = s5l8940_tlbiall_write },
    { .name = "QEMU_CALL", .cp = 15, .opc1 = 3, .crn = 15, .crm = 15,
      .opc2 = 0, .access = PL0_RW, .state = ARM_CP_STATE_AA32,
      /* Not ARM_CP_IO: the handler takes the BQL for the calls that need it. */
      .type = ARM_CP_NO_RAW | ARM_CP_RAISES_EXC, /* gles_guest_rw */
      .readfn = qemu_call_status,
      .writefn = s5l8940_qemu_call },
};

/*
 * The PMGR's core control (enable_core): core n powers on at its reset vector, PA 0, where the
 * kernel has copied its exception vectors (its reset handler takes the secondary from there), in
 * SVC mode with the MMU off, as a core leaving reset on the A5; or powers off.
 */
static void s5l8940_core_enable(void *opaque, int n, int level)
{
    S5L8940MachineState *s = opaque;
    int ret;

    if (n == 0 || n >= S5L8940_MAX_CPUS || !s->cpus[n]) {
        return;
    }
    if (level) {
        ret = arm_set_cpu_on(s->cpus[n]->mp_affinity, 0, 0, 1, false);
    } else {
        ret = arm_set_cpu_off(s->cpus[n]->mp_affinity);
    }
    if (ret != QEMU_ARM_POWERCTL_RET_SUCCESS && ret != QEMU_ARM_POWERCTL_ALREADY_ON &&
        ret != QEMU_ARM_POWERCTL_IS_OFF) {
        warn_report("s5l8940: cpu%d power %s failed (%d)", n, level ? "on" : "off", ret);
    }
}

/* What the board itself holds; its devices and register files describe their own. */
static int s5l8940_post_load(void *opaque, int version_id)
{
    S5L8940MachineState *s = opaque;

    if (s->display && s->backlight_level) {
        s5l8930_display_set_backlight(s->display, (s->backlight_level * 255 + 0x3ff) / 0x7ff);
    }
    return 0;
}

static const VMStateDescription vmstate_s5l8940 = {
    .name = "s5l8940",
    .version_id = 1,
    .minimum_version_id = 1,
    .post_load = s5l8940_post_load,
    .fields = (const VMStateField[]) {
        VMSTATE_UINT32_ARRAY(sac_regs, S5L8940MachineState, 0x40),
        VMSTATE_UINT32(backlight_level, S5L8940MachineState),
        VMSTATE_BOOL(ring_silent, S5L8940MachineState),
        VMSTATE_END_OF_LIST()
    }
};

/*
 * The Wi-Fi chip's firmware half, the board's chip as the SDIO dongle model. Frames go to -netdev ...,id=wifi0; without
 * one the chip is there with no network behind it.
 */
static IPodTouchSDIOState *s5l8940_wifi_chip(S5L8940MachineState *s)
{
    BCMSDIOChip chip = s->board->wifi;
    IPodTouchSDIOState *dongle = IPOD_TOUCH_SDIO(qdev_new(TYPE_IPOD_TOUCH_SDIO));

    memcpy(chip.mac, s->wifi_mac, sizeof(chip.mac));
    ipod_touch_sdio_set_chip(dongle, &chip);
    dongle->card_present = !s->board->wifi_on_usb;
    sysbus_realize_and_unref(SYS_BUS_DEVICE(dongle), &error_fatal);
    ipod_touch_sdio_setup_net(dongle);
    return dongle;
}

/* The chip as an SDIO card (DT arm-io/sdio), as on the A4 boards: behind the SDHC and the IOP's SDIO task. */
static DeviceState *s5l8940_add_sdio_wifi(S5L8940MachineState *s)
{
    IPodTouchSDIOState *card = s5l8940_wifi_chip(s);
    DeviceState *sdio = qdev_new(TYPE_S5L8930_SDIO);
    SysBusDevice *sbd = SYS_BUS_DEVICE(sdio);

    object_property_set_link(OBJECT(sdio), "card", OBJECT(card), &error_fatal);
    qdev_prop_set_uint32(sdio, "dram-base", S5L8940_DRAM_BASE);
    sysbus_realize_and_unref(sbd, &error_fatal);
    sysbus_mmio_map(sbd, 0, S5L8940_SDIO_BASE);
    sysbus_connect_irq(sbd, 0, s5l8940_irq(s, S5L8940_IRQ_SDIO));
    sysbus_connect_irq(SYS_BUS_DEVICE(card), 0, qdev_get_gpio_in(sdio, 0));
    return sdio;
}

/* The chip on the EHCI's port 3 (hw/arm/bcm43xx_usb.c). */
static void s5l8940_add_usb_wifi(S5L8940MachineState *s, DeviceState *ehci)
{
    IPodTouchSDIOState *dongle = s5l8940_wifi_chip(s);
    DeviceState *wifi = qdev_new(TYPE_BCM43XX_USB);

    object_property_set_link(OBJECT(wifi), "dongle", OBJECT(dongle), &error_abort);
    qdev_prop_set_string(wifi, "port", "3");
    qdev_realize_and_unref(wifi, BUS(&SYS_BUS_EHCI(ehci)->ehci.bus), &error_fatal);
    qdev_connect_gpio_out_named(DEVICE(s->pmu), "gpio", s->board->wifi_reset, qdev_get_gpio_in_named(wifi, "reset", 0));
    qdev_connect_gpio_out(s->gpio, S5L8930_GPIO_PIN(s->board->wifi_host_ready), qdev_get_gpio_in_named(wifi, "host-ready", 0));
    qdev_connect_gpio_out_named(wifi, "device-ready", 0,
                                qdev_get_gpio_in(s->gpio, S5L8930_GPIO_PIN(s->board->wifi_device_ready)));
}

static void s5l8940_init(MachineState *machine)
{
    S5L8940MachineState *s = S5L8940_MACHINE(machine);
    MemoryRegion *sysmem = get_system_memory();
    Object *cpuobj;
    DeviceState *dev, *dart_nrt;
    SysBusDevice *sbd;
    int i;

    if (!s->kboot_path) {
        error_report("s5l8940: kboot= is required");
        exit(1);
    }
    s->board = S5L8940_MACHINE_GET_CLASS(s)->board;

    /*
     * The Cortex-A9s, -smp 1 or 2. cpu1 comes out of reset powered off, as on the
     * A5, until the kernel's enable_core (the PMGR) starts it. With -smp 1 the kboot
     * device tree must not show cpu1 (ios-prep --cpus 1), or the kernel waits for it.
     */
    for (i = 0; i < machine->smp.cpus; i++) {
        cpuobj = object_new(machine->cpu_type);
        s->cpus[i] = ARM_CPU(cpuobj);
        object_property_set_link(cpuobj, "memory", OBJECT(sysmem), &error_abort);
        if (object_property_find(cpuobj, "has_el3")) {
            object_property_set_bool(cpuobj, "has_el3", false, &error_fatal);
        }
        if (object_property_find(cpuobj, "has_el2")) {
            object_property_set_bool(cpuobj, "has_el2", false, &error_fatal);
        }
        object_property_set_bool(cpuobj, "start-powered-off", i > 0, &error_fatal);
        object_property_set_bool(cpuobj, "realized", true, &error_fatal);
        define_arm_cp_regs(s->cpus[i], s5l8940_cp_reginfo);
        object_unref(cpuobj);
    }
    s->cpu = s->cpus[0];

    memory_region_init_ram(&s->dram, NULL, "s5l8940.dram", S5L8940_DRAM_SIZE, &error_fatal);
    memory_region_add_subregion(sysmem, S5L8940_DRAM_BASE, &s->dram);
    /*
     * PA 0 is DRAM's first page, as on the A4 boards (ipad1.c): the 6.x
     * kernel ml_io_maps PA 0 and copies its exception vectors there for a
     * core reset to land on; without a page here the copy aborts.
     */
    memory_region_init_alias(&s->dram_lo, NULL, "s5l8940.dram-lo", &s->dram, 0, 0x1000);
    memory_region_add_subregion(sysmem, 0, &s->dram_lo);

    /*
     * Everything in the peripheral window that has no model yet. Real devices
     * added below sit on top of this at higher priority.
     */
    create_unimplemented_device("s5l8940.periph", S5L8940_PERIPH_BASE, S5L8940_PERIPH_SIZE);

    /* The L2C-310 the kernel's platform_cache function sets up, and its second window. */
    sysbus_create_simple("l2x0", S5L8940_PL310_BASE, NULL);
    s->pl310_cif = s5l8940_regfile(s, "s5l8940.pl310-cif", S5L8940_PL310_AUX_BASE, 0x2000, NULL, 0);
    s->armio[0] = s5l8940_regfile(s, "s5l8940.arm-io0", S5L8940_ARMIO_BASE(0), 0x1000, NULL, 0);
    s->armio[1] = s5l8940_regfile(s, "s5l8940.arm-io1", S5L8940_ARMIO_BASE(1), 0x1000, NULL, 0);
    {
        static const uint32_t dwi_done[] = { 0x10, 1, 0x20, 1, 0x40, 1 };

        s->dwi = s5l8940_regfile(s, "s5l8940.dwi", S5L8940_DWI_BASE, 0x1000, dwi_done, ARRAY_SIZE(dwi_done));
    }

    dev = qdev_new(TYPE_S5L8940_AIC);
    s->aic = dev;
    sbd = SYS_BUS_DEVICE(dev);
    qdev_prop_set_uint32(dev, "num-cpus", 2);
    qdev_prop_set_uint32(dev, "num-irqs", S5L8940_AIC_NUM_IRQS);
    sysbus_realize_and_unref(sbd, &error_fatal);
    sysbus_mmio_map(sbd, 0, S5L8940_AIC_BASE);
    for (i = 0; i < machine->smp.cpus; i++) {
        sysbus_connect_irq(sbd, S5L8940_AIC_IRQ(i), qdev_get_gpio_in(DEVICE(s->cpus[i]), ARM_CPU_IRQ));
        sysbus_connect_irq(sbd, S5L8940_AIC_FIQ(i), qdev_get_gpio_in(DEVICE(s->cpus[i]), ARM_CPU_FIQ));
    }

    /*
     * PMGR: the A4 model (PLLs, clock gates, event timers, POWER_ID). The A5
     * keeps the block's layout; its timers' AIC vectors are not in the DT, so
     * they stay unconnected until the kernel shows which it uses.
     */
    dev = qdev_new(TYPE_S5L8930_PMGR);
    s->pmgr = dev;
    sbd = SYS_BUS_DEVICE(dev);
    qdev_prop_set_uint8(dev, "board-id", s->board->board_id);
    qdev_prop_set_uint32(dev, "gates", 0x78);       /* the kernel polls gate 0x44 and pulses 0x5c */
    qdev_prop_set_bit(dev, "clkcfg-hi", true);      /* clock configs at 0x200-0x300 too */
    qdev_prop_set_uint32(dev, "cores", S5L8940_MAX_CPUS);
    qdev_prop_set_bit(dev, "a5", true);             /* the A5's watchdog (+0x3020) and registers */
    sysbus_realize_and_unref(sbd, &error_fatal);
    sysbus_mmio_map(sbd, 0, S5L8940_PMGR_BASE);
    sysbus_connect_irq(sbd, 2, s5l8940_irq(s, S5L8940_IRQ_WDT));
    for (i = 0; i < S5L8940_MAX_CPUS; i++) {
        qdev_connect_gpio_out_named(dev, "core-enable", i,
                                    qemu_allocate_irq(s5l8940_core_enable, s, i));
    }

    dev = qdev_new(TYPE_S5L8930_GPIO);
    s->gpio = dev;
    sbd = SYS_BUS_DEVICE(dev);
    qdev_prop_set_uint32(dev, "ports", S5L8940_GPIO_PORTS);
    qdev_prop_set_uint32(dev, "int-groups", S5L8940_GPIO_INT_GROUPS);
    qdev_prop_set_bit(dev, "straps", false);        /* 0x607 is the iPad mini's i2c1 clock: low, its driver panicked */
    sysbus_realize_and_unref(sbd, &error_fatal);
    sysbus_mmio_map(sbd, 0, S5L8940_GPIO_BASE);
    sysbus_connect_irq(sbd, 0, s5l8940_irq(s, S5L8940_IRQ_GPIO));
    /*
     * The HSIC radios' DEVICE_READY inputs rest low: no modem answers, and the Wi-Fi chip raises its own once it's up.
     */
    if (s->board->wifi_on_usb) {
        s5l8930_gpio_set_rest_level(dev, S5L8930_GPIO_PIN(s->board->wifi_device_ready), false);
    }
    if (s->board->modem_ready) {
        s5l8930_gpio_set_rest_level(dev, S5L8930_GPIO_PIN(s->board->modem_ready), false);
    }
    s5l8940_apply_ring_switch(s);

    /*
     * CDMA with its AES filter: the A4 model at the A5's addresses (same layout,
     * 44 channels where the A4 has 38; the last six fall into the unimplemented
     * window). bsd_init's IOSecureBSDRoot waits until a kext asks the platform
     * "SecureRoot", and the asker is the AES accelerator this block provides.
     */
    dev = qdev_new(TYPE_S5L8930_CDMA);
    qdev_prop_set_uint64(dev, "dram-base", S5L8940_DRAM_BASE);
    qdev_prop_set_uint64(dev, "dram-size", S5L8940_DRAM_SIZE);
    qdev_prop_set_uint32(dev, "uart-base", S5L8940_UART_BASE(0));
    qdev_prop_set_uint32(dev, "paced-base", S5L8940_I2S_BASE(0));
    qdev_prop_set_uint32(dev, "paced-ports", s->board->cs42l81 ? 8 : 4);     /* the MCAs are at 6 and 7 */
    qdev_prop_set_uint8(dev, "version", 3);         /* DT cdma-version */
    sbd = SYS_BUS_DEVICE(dev);
    sysbus_realize_and_unref(sbd, &error_fatal);
    sysbus_mmio_map(sbd, 0, S5L8940_CDMA_BASE);
    sysbus_mmio_map(sbd, 1, S5L8940_AES_BASE);
    for (i = 1; i < S5L8930_CDMA_CHANNELS; i++) {
        sysbus_connect_irq(sbd, i, s5l8940_irq(s, S5L8940_IRQ_CDMA(i)));
    }

    /*
     * The IOP, high-level (hw/arm/s5l8940_iop.c): AppleA5IOP's control block at
     * 0x3F300000, the doorbell the AP rings through the AIC ("IPID" 3) and the
     * EmbeddedIOP rings in DRAM. AppleIOPFMI's PPN commands come to it next.
     */
    dev = qdev_new(TYPE_S5L8940_IOP);
    object_property_add_child(OBJECT(machine), "iop", OBJECT(dev));
    object_property_set_link(OBJECT(dev), "aic", OBJECT(s->aic), &error_abort);
    if (s->nand_path) {
        qdev_prop_set_string(dev, "nand", s->nand_path);
    }
    if (s->nand_overlay) {
        qdev_prop_set_string(dev, "nand-overlay", s->nand_overlay);
    }
    if (!s->board->wifi_on_usb) {
        object_property_set_link(OBJECT(dev), "sdio", OBJECT(s5l8940_add_sdio_wifi(s)), &error_abort);
    }
    sbd = SYS_BUS_DEVICE(dev);
    sysbus_realize_and_unref(sbd, &error_fatal);
    sysbus_mmio_map(sbd, 0, S5L8940_IOP_BASE);
    qdev_connect_gpio_out_named(s->aic, "doorbell", 0, qdev_get_gpio_in_named(dev, "doorbell", 0));

    /*
     * The AE2 audio coprocessor, high-level (hw/arm/s5l8940_ae2.c): AppleA5AE2's control block,
     * mailbox, power and configuration blocks and SRAM, its interrupt on AIC 97. The audio stack
     * starts and sleeps it around every sound and mediaserverd's audio session waits for its
     * answers; the PCM itself goes through i2s0 (below), not the AE2.
     */
    dev = qdev_new(TYPE_S5L8940_AE2);
    sbd = SYS_BUS_DEVICE(dev);
    sysbus_realize_and_unref(sbd, &error_fatal);
    sysbus_mmio_map(sbd, 0, S5L8940_AE2_CTRL_BASE);
    sysbus_mmio_map(sbd, 1, S5L8940_AE2_MBOX_BASE);
    sysbus_mmio_map(sbd, 2, S5L8940_AE2_PWR_BASE);
    sysbus_mmio_map(sbd, 3, S5L8940_AE2_CFG_BASE);
    sysbus_mmio_map(sbd, 4, S5L8940_AE2_SRAM_BASE);
    sysbus_connect_irq(sbd, 0, s5l8940_irq(s, S5L8940_IRQ_AE2));

    /*
     * I2S0-3, the A4's Samsung block (hw/arm/s5l8930_i2s.c) at the A5's bases (i2s-version 3).
     * AppleSamsungI2S's stop path writes +0x00 <- 0x34 and spins on bit 1 ("drained") with
     * IODelay; on the unimplemented window it pinned the CPU from the codec's start on.
     * The system's PCM (AppleARMIISAudio's engine, i2s0/audio0 = the CS42L63) goes from DRAM to
     * i2s0's TX FIFO (+0x10) on CDMA channel 0x1f, paced by the CDMA model at the port's rate:
     * i2s0 is the one with "audio-out", to QEMU's default audio backend, as on the A4 boards. The
     * rate is NCO n's frequency word, 64 * fs, at PMGR+0x114 + 0x10 n
     * on the A5 (10B329 writes 0x002b1100, 44.1 kHz, for i2s0).
     */
    s5l8930_nco_bclk0 = S5L8940_PMGR_BASE + 0x114;
    for (i = 0; i < 4; i++) {
        dev = qdev_new(TYPE_S5L8930_I2S);
        qdev_prop_set_uint8(dev, "port", i);
        qdev_prop_set_bit(dev, "audio-out", i == 0);
        sbd = SYS_BUS_DEVICE(dev);
        sysbus_realize_and_unref(sbd, &error_fatal);
        sysbus_mmio_map(sbd, 0, S5L8940_I2S_BASE(i));
    }
    /* The S5L8942's two MCAs: mca0 plays on the speaker, mca1 takes the voice processor's reference. */
    for (i = 6; s->board->cs42l81 && i < 8; i++) {
        dev = qdev_new(TYPE_S5L8930_I2S);
        qdev_prop_set_uint8(dev, "port", i);
        qdev_prop_set_bit(dev, "mca", true);
        qdev_prop_set_bit(dev, "audio-out", i == 6);
        sysbus_realize_and_unref(SYS_BUS_DEVICE(dev), &error_fatal);
        sysbus_mmio_map(SYS_BUS_DEVICE(dev), 0, S5L8940_I2S_BASE(i));
    }
    if (s->board->cs42l81) {
        ipod_touch_spi_create(S5L8940_SPI_BASE(2), s5l8940_irq(s, S5L8940_IRQ_SPI(2)), 2, TYPE_CS42L81, false);
    }

    /* I2C controllers (i2c,s5l8940x; hw/arm/s5l8940_i2c.c) and the board's slaves. */
    {
        const S5L8940I2CDevice *slaves = s->board->i2c;
        I2CBus *bus[3];
        DeviceState *compass = NULL;

        for (i = 0; i < 3; i++) {
            dev = qdev_new(TYPE_S5L8940_I2C);
            sbd = SYS_BUS_DEVICE(dev);
            sysbus_realize_and_unref(sbd, &error_fatal);
            sysbus_mmio_map(sbd, 0, S5L8940_I2C_BASE(i));
            sysbus_connect_irq(sbd, 0, s5l8940_irq(s, S5L8940_IRQ_I2C(i)));
            bus[i] = I2C_BUS(qdev_get_child_bus(dev, "i2c"));
        }
        for (i = 0; i < ARRAY_SIZE(s->board->i2c) && slaves[i].type; i++) {
            I2CSlave *slave = i2c_slave_new(slaves[i].type, slaves[i].addr);

            bool accel = object_dynamic_cast(OBJECT(slave), TYPE_LIS302DL);

            if (accel) {
                s->accel = LIS302DL(slave);
                object_property_add_child(OBJECT(machine), "accelerometer", OBJECT(slave));   /* orientation */
                qdev_prop_set_uint8(DEVICE(slave), "whoami",
                                    s->board->accel_int[0] ? ACCEL_WHOAMI_AP3DSH : ACCEL_WHOAMI_LIS331DLH);
                qdev_prop_set_string(DEVICE(slave), "dt-orientation", s->board->accel_dt);
            }
            if (object_dynamic_cast(OBJECT(slave), TYPE_S5L8930_AK8973)) {
                compass = DEVICE(slave);
                qdev_prop_set_string(compass, "dt-orientation", s->board->compass_dt);
            }
            if (!strcmp(slaves[i].type, TYPE_S5L8930_L3G4200D)) {
                qdev_prop_set_string(DEVICE(slave), "dt-orientation", s->board->gyro_dt);
                if (s->accel) {
                    /* the gyro sees each attitude change as a turn, as ipad1.c's (made after the accelerometer) */
                    s->accel->motion = true;
                }
            }
            i2c_slave_realize_and_unref(slave, bus[slaves[i].bus], &error_fatal);
            if (accel) {
                lis302dl_apply_orientation(s->accel, 1);     /* upright; its init ran before the mount was set */
                for (int n = 0; n < 2 && s->board->accel_int[n]; n++) {
                    qdev_connect_gpio_out(DEVICE(slave), n,
                                          qdev_get_gpio_in(s->gpio, S5L8930_GPIO_PIN(s->board->accel_int[n])));
                }
            }
            if (!strcmp(slaves[i].type, TYPE_S5L8930_L3G4200D)) {
                /* Pin levels, not inverted. Unwired, iOS slowed to a crawl once it knew it had a gyro (product_id). */
                for (int n = 0; n < 2; n++) {
                    qdev_connect_gpio_out(DEVICE(slave), n,
                                          qdev_get_gpio_in(s->gpio, S5L8930_GPIO_PIN(s->board->gyro_int[n])));
                }
                if (s->accel) {
                    s5l8930_l3g_set_accel(DEVICE(slave), s->accel);
                }
            }
            if (!strcmp(slaves[i].type, TYPE_TRISTAR)) {
                qdev_connect_gpio_out(DEVICE(slave), 0, qdev_get_gpio_in(s->gpio, S5L8930_GPIO_PIN(s->board->tristar_int)));
                qdev_connect_gpio_out_named(DEVICE(slave), "power", 0,
                                            qdev_get_gpio_in_named(DEVICE(s->pmu), "vbus", 0));     /* made before it */
            }
            if (object_dynamic_cast(OBJECT(slave), TYPE_S5L8940_PMU)) {
                s->pmu = OBJECT(slave);
                object_property_set_uint(s->pmu, "gpio-levels", s->board->pmu_gpio_levels, &error_abort);
                s5l8940_battery_update(s);
                qdev_connect_gpio_out(DEVICE(slave), 0,
                                      qemu_irq_invert(qdev_get_gpio_in(s->gpio, S5L8930_GPIO_PIN(s->board->pmu_int ?: 0x00d))));
            }
        }
        if (compass && s->accel) {
            s5l8930_ak8973_set_accel(compass, s->accel);     /* how the device is held turns its field */
        }
    }

    /*
     * USB, as ipad1.c: the iPod's PHY register file and Synopsys DWC OTG core
     * in device mode (the A5 keeps both layouts; GHWCFG as the A4's), with
     * the OTG's built-in host enumerating the device when no usbmuxd bridge
     * is dialed (IT_USB_TCP=host:port), plus plain EHCI and OHCI for the host
     * side. The restore ramdisk's restored_external brings the stack up and
     * the EHCI's init panicked on the unimplemented window.
     */
    {
        static uint32_t hwcfg[] = { 0, 0x7a8f60d0, 0x082000e8, 0x01f08024 };

        dev = qdev_new(TYPE_IPOD_TOUCH_USB_PHYS);
        sbd = SYS_BUS_DEVICE(dev);
        sysbus_realize_and_unref(sbd, &error_fatal);
        sysbus_mmio_map(sbd, 0, S5L8940_USB_PHY_BASE);

        dev = ipod_touch_init_usb_otg(s5l8940_irq(s, S5L8940_IRQ_USB_OTG), hwcfg);
        s->usb_otg = S5L8900USBOTG(dev);
        synopsys_usb_set_tcp_addr(s->usb_otg, s->usb_tcp_addr);
        s->usb_otg->builtin_host = !s->usb_otg->server_host && !getenv("IT_USB_TCP");
        s->usb_otg->host_charge = true;
        s->usb_otg->withhold_charge = false;
        sysbus_realize_and_unref(SYS_BUS_DEVICE(dev), &error_fatal);
        memory_region_add_subregion(sysmem, S5L8940_USB_OTG_BASE, &s->usb_otg->iomem);

        dev = qdev_new(TYPE_EXYNOS4210_EHCI);
        sbd = SYS_BUS_DEVICE(dev);
        sysbus_realize_and_unref(sbd, &error_fatal);
        sysbus_mmio_map(sbd, 0, S5L8940_USB_EHCI_BASE);
        sysbus_connect_irq(sbd, 0, s5l8940_irq(s, S5L8940_IRQ_USB_EHCI));
        memory_region_init_ram(&s->usb_sram, NULL, "s5l8940.usb-sram", S5L8940_USB_SRAM_SIZE, &error_fatal);
        memory_region_add_subregion(sysmem, S5L8940_USB_SRAM_BASE, &s->usb_sram);
        if (s->board->wifi_on_usb) {
            s5l8940_add_usb_wifi(s, dev);
        }

        for (i = 0; i < 2; i++) {
            dev = qdev_new(TYPE_SYSBUS_OHCI);
            qdev_prop_set_uint32(dev, "num-ports", 1);      /* DT port-count */
            sbd = SYS_BUS_DEVICE(dev);
            sysbus_realize_and_unref(sbd, &error_fatal);
            sysbus_mmio_map(sbd, 0, i ? S5L8940_USB_OHCI1_BASE : S5L8940_USB_OHCI0_BASE);
            sysbus_connect_irq(sbd, 0, s5l8940_irq(s, i ? S5L8940_IRQ_USB_OHCI1 : S5L8940_IRQ_USB_OHCI0));
        }
    }

    /*
     * The panel: the A4 display model (DisplayPipe0, CLCD, RGBOUT and its
     * control block, TV-out) at the A5's addresses, the same register offsets
     * (AppleH4PDisplayPipe/AppleH4PCLCD are the A5 builds of the A4 drivers),
     * scanning out to the QEMU console. Its reset leaves the block as iBoot
     * hands it over, UI0 live on boot_args' framebuffer and the CLCD's timing
     * generator running: the 6.x AppleCLCD::start_hardware adopts only that
     * ("CLCD not initied by iBoot, driver will not load" otherwise) and
     * without it IOMobileFramebuffer has no main display for backboardd.
     * The clcd node has no iommu-parent (fMapper 0), so the pipe's layer bases
     * are physical addresses and the model's dart2 is left unmapped.
     */
    {
        uint32_t fb_base = 0x9f700000, fb_w = 640, fb_h = 960;

        if (!s5l8940_kboot_video(s->kboot_path, &fb_base, &fb_w, &fb_h)) {
            warn_report("s5l8940: no Video in the kboot bundle's boot_args, assuming 640x960 at 0x9f700000");
        }
        dev = qdev_new(TYPE_S5L8930_DISPLAY);
        s->display = dev;
        object_property_add_child(OBJECT(machine), "display", OBJECT(dev));  /* swaps, frame-timeline */
        qdev_prop_set_uint64(dev, "fb-base", fb_base);
        qdev_prop_set_uint16(dev, "width", fb_w);
        qdev_prop_set_uint16(dev, "height", fb_h);
        qdev_prop_set_uint8(dev, "generation", 4);      /* AppleH4PDisplayPipe's window layout and layer MMU */
        sbd = SYS_BUS_DEVICE(dev);
        sysbus_realize_and_unref(sbd, &error_fatal);
        sysbus_mmio_map(sbd, 0, S5L8940_DISP_PIPE0_BASE);
        sysbus_mmio_map(sbd, 1, S5L8940_CLCD_BASE);
        sysbus_mmio_map(sbd, 3, S5L8940_RGBOUT_BASE);
        sysbus_mmio_map(sbd, 4, S5L8940_TVOUT_BASE);
        sysbus_mmio_map(sbd, 5, S5L8940_RGBOUT2_BASE);
        sysbus_connect_irq(sbd, 0, s5l8940_irq(s, S5L8940_IRQ_DISP_PIPE0));
        sysbus_connect_irq(sbd, 1, s5l8940_irq(s, S5L8940_IRQ_CLCD));
        sysbus_connect_irq(sbd, 2, s5l8940_irq(s, S5L8940_IRQ_RGBOUT_PIPE));

        /*
         * MIPI-DSIM, the Samsung IP the A4 boards share with the iPod, with the
         * link as iBoot's pinot_init leaves it (HS clock running). The panel
         * ID ApplePinotLCD wants is the DT's lcd-panel-id (tools/ios-prep
         * writes it); the kernel never reads it over the link.
         */
        dev = qdev_new(TYPE_IPOD_TOUCH_MIPI_DSI);
        IPOD_TOUCH_MIPI_DSI(dev)->hs_clock_at_reset = true;
        qdev_prop_set_uint32(dev, "lanes", 4);            /* DT #lanes */
        sbd = SYS_BUS_DEVICE(dev);
        sysbus_realize_and_unref(sbd, &error_fatal);
        sysbus_mmio_map(sbd, 0, S5L8940_DSIM_BASE);
        sysbus_connect_irq(sbd, 0, s5l8940_irq(s, S5L8940_IRQ_DSIM));
        memory_region_init_io(&s->sac, OBJECT(s), &s5l8940_sac_ops, s->sac_regs, "s5l8940.sac",
                              sizeof(s->sac_regs));
        memory_region_add_subregion(sysmem, S5L8940_SAC_BASE, &s->sac);

        /* The two DARTs AppleS5L8930XDART programs at boot (jpeg/scaler, isp). */
        dart_nrt = sysbus_create_simple(TYPE_S5L8930_DART, S5L8940_DART_NRT_BASE, NULL);
        sysbus_create_simple(TYPE_S5L8930_DART, S5L8940_DART_RT_BASE, NULL);

        /*
         * The CLCD's third window (clcd reg[2], 0x39300000, 0x1000): AppleH4PCLCD zeroes some thirty words of it
         * and reads them back around the panel's power states. A register file.
         */
        s5l8940_regfile(s, "s5l8940.clcd-aux", S5L8940_CLCD_AUX_BASE, 0x1000, NULL, 0);

        /*
         * The i2s-switch (i2s-switch,s5l8940x; AppleAE2MCA): the routes between the I2S ports, the codec,
         * Highland Park and the baseband, which the AP computes and writes (+0x00..+0x3c). A register file:
         * the PCM itself goes from i2s0's FIFO to the host whatever the routes say.
         */
        s5l8940_regfile(s, "s5l8940.i2s-switch", S5L8940_I2S_SWITCH_BASE, 0x1000, NULL, 0);

        /*
         * The two M2 scalers (scaler,s5l8940x|s5l8720x; AppleM2ScalerCSCDriver) and the JPEG codec
         * (jpeg,s5l8940x|s5l8920x), the A4 boards' models behind dart-nrt: mapper-jpeg streams 0-1,
         * mapper-scaler 2-3. Unmodeled, the driver loaded the scalers' coefficient tables into nothing and
         * AppleJPEGHal polled the codec's reset 10,000 times at every boot ("SW Reset failed").
         * ponytail: the scalers' block version is the A4's (0x20007, ipad1.c); read +0x260 off a 4S.
         */
        for (i = 0; i < 2; i++) {
            DeviceState *scaler = sysbus_create_simple("ipodtouch.scaler", S5L8940_SCALER_BASE(i),
                                                       s5l8940_irq(s, S5L8940_IRQ_SCALER(i)));

            ipod_scaler_set_iommu(scaler, s5l8940_dart_nrt_scaler_xlate, dart_nrt, 2 + i);
            ipod_scaler_set_version(scaler, 0x20007);
        }
        dev = sysbus_create_simple("s5l8920.jpeg", S5L8940_JPEG_BASE, s5l8940_irq(s, S5L8940_IRQ_JPEG));
        s5l8920_jpeg_set_iommu(dev, s5l8940_dart_nrt_jpeg_xlate, dart_nrt);
    }

    /*
     * spi1 and the multitouch digitizer on it: the A4 SPI block (AppleSamsungSPI drives the same
     * Samsung IP) and the multitouch model with the board's sensor. The 4S's kernel sends N94.mtprops'
     * N1F56 firmware (56264 bytes) in one CDMA burst into TXDATA, so the TX FIFO holds 64 KiB. ATN
     * interrupts on the board's mt_atn; its reset and the PMU's LDOs are not modeled (it is always powered).
     */
    dev = qdev_new(TYPE_IPOD_TOUCH_SPI);
    qdev_prop_set_uint8(dev, "index", 1);
    qdev_prop_set_string(dev, "peripheral", "multitouch");
    qdev_prop_set_uint32(dev, "tx-fifo-depth", 0x10000);
    sbd = SYS_BUS_DEVICE(dev);
    sysbus_realize_and_unref(sbd, &error_fatal);
    sysbus_mmio_map(sbd, 0, S5L8940_SPI_BASE(1));
    sysbus_connect_irq(sbd, 0, s5l8940_irq(s, S5L8940_IRQ_SPI(1)));
    s->mt = IPOD_TOUCH_SPI(dev)->mt;
    s->mt->profile = s->board->mt_profile;
    qdev_connect_gpio_out_named(DEVICE(s->mt), "atn", 0,
                                qdev_get_gpio_in(s->gpio, S5L8930_GPIO_PIN(s->board->mt_atn)));
    qemu_add_mouse_event_handler(s5l8940_mouse_event, s, 1, "A5 Touchscreen");
    qemu_input_handler_register(s->gpio, &s5l8940_kbd_handler);
    qemu_input_handler_register(s->gpio, &s5l8940_mtt_handler);

    /*
     * Samsung UARTs, as the device trees have them (the iPad 2 has no uart1, the iPod no uart0): the board's
     * console_uart is the kernel's console (-serial), uart1 else its debug port (the second -serial); uart3
     * (Bluetooth HCI) is silent: nothing is attached, as on the fork's A4
     * boards, but the block must exist, or AppleOnboardSerial's rx DMA path
     * reads zeros where it expects FIFO status and panics on its queue
     * accounting (AppleSimpleUARTSync.cpp:2177) when BlueTool opens uart3. A modem's and a GPS's
     * (silent_uarts) are the same.
     */
    for (i = 0; i < 5; i++) {
        if (!((1 << 0 | 1 << 1 | 1 << 3 | s->board->silent_uarts) & 1 << i)) {
            continue;
        }
        exynos4210_uart_create(S5L8940_UART_BASE(i), 256, i,
                               i == s->board->console_uart ? serial_hd(0) : i == 1 ? serial_hd(1) : NULL,
                               s5l8940_irq(s, S5L8940_IRQ_UART(i)), true);
    }
    /*
     * uart5 carries the battery's gas gauge (DT uart5/gas-gauge, gas-gauge,bq27540|gas-gauge,hdq): the
     * iPhone 4's bq27540 model the n90 board uses (hw/arm/s5l8930_hdq.c), which configd's
     * AppleHDQGasGauge plugin polls over HDQ; that is what SpringBoard's battery shows. A 16-byte FIFO
     * as the silicon's (ipad1.c has why). Without it the status bar showed the PMU power source's
     * one-off estimate from the battery voltage. The level is the
     * battery-level property (default 80), charging while the USB host's cable is in (always here).
     */
    if (s->board->gauge_mah) {
        s->gauge = qemu_chardev_new(NULL, TYPE_CHARDEV_S5L8930_HDQ, NULL, NULL, &error_abort);
        s5l8930_hdq_set_capacity(s->gauge, s->board->gauge_mah);
        s5l8930_hdq_set_device_type(s->gauge, 0x0540);
        s5l8930_hdq_set_battery(s->gauge, s->battery_level, true);
        exynos4210_uart_create(S5L8940_UART_BASE(5), 16, 5, s->gauge, s5l8940_irq(s, S5L8940_IRQ_UART(5)), true);
    }

    qemu_register_reset(s5l8940_cpu_reset, s);
    vmstate_register_any(NULL, &vmstate_s5l8940, s);
}

static char *s5l8940_get_kboot(Object *obj, Error **errp)
{
    return g_strdup(S5L8940_MACHINE(obj)->kboot_path);
}

static void s5l8940_set_kboot(Object *obj, const char *value, Error **errp)
{
    S5L8940MachineState *s = S5L8940_MACHINE(obj);

    g_free(s->kboot_path);
    s->kboot_path = g_strdup(value);
}

static char *s5l8940_get_nand_overlay(Object *obj, Error **errp)
{
    return g_strdup(S5L8940_MACHINE(obj)->nand_overlay);
}

static void s5l8940_set_nand_overlay(Object *obj, const char *value, Error **errp)
{
    S5L8940MachineState *s = S5L8940_MACHINE(obj);

    g_free(s->nand_overlay);
    s->nand_overlay = g_strdup(value);
}

static char *s5l8940_get_nand(Object *obj, Error **errp)
{
    return g_strdup(S5L8940_MACHINE(obj)->nand_path);
}

static void s5l8940_set_nand(Object *obj, const char *value, Error **errp)
{
    S5L8940MachineState *s = S5L8940_MACHINE(obj);

    g_free(s->nand_path);
    s->nand_path = g_strdup(value);
}

/*
 * The battery's state of charge goes to the gas gauge and to the PMU's battery voltage (ADC mux 4).
 * The level the guest shows (lockdown's BatteryCurrentCapacity, the status bar) is AppleD1881PMUPowerSource's
 * look-up of that voltage, read at boot, in its battery-data curve for the charger node's battery-family 3
 * (the "0003-default" entry of the kext's IOKit personality, 10B329; the D1946's kext has the same one): the voltages below, at 0, 5, 10 ...
 * 100 %, interpolated from that curve's own points. So the level is set by the voltage at boot; a change at
 * run time reaches the gauge, which configd's AppleHDQGasGauge only reads at start (its firmware version).
 */
static const uint16_t s5l8940_battery_curve_mv[21] = {
    3000, 3707, 3747, 3770, 3790, 3800, 3814, 3824, 3838, 3853, 3877,
    3888, 3918, 3947, 3977, 4008, 4037, 4082, 4122, 4150, 4200,
};

static void s5l8940_battery_update(S5L8940MachineState *s)
{
    int lo = MIN(s->battery_level / 5, 19), frac = s->battery_level - lo * 5;
    int mv = s5l8940_battery_curve_mv[lo] + (s5l8940_battery_curve_mv[lo + 1] - s5l8940_battery_curve_mv[lo]) * frac / 5;

    if (s->pmu) {
        object_property_set_uint(s->pmu, "vbat-mv", mv, &error_abort);
    }
    if (s->gauge) {
        s5l8930_hdq_set_battery(s->gauge, s->battery_level, true);
    }
}

static void s5l8940_get_battery_level(Object *obj, Visitor *v, const char *name, void *opaque, Error **errp)
{
    int64_t value = S5L8940_MACHINE(obj)->battery_level;

    visit_type_int(v, name, &value, errp);
}

static void s5l8940_set_battery_level(Object *obj, Visitor *v, const char *name, void *opaque, Error **errp)
{
    S5L8940MachineState *s = S5L8940_MACHINE(obj);
    int64_t value;

    if (!visit_type_int(v, name, &value, errp)) {
        return;
    }
    if (value < 0 || value > 100) {
        error_setg(errp, "battery-level must be between 0 and 100");
        return;
    }
    s->battery_level = value;
    s5l8940_battery_update(s);
}

static void s5l8940_get_backlight(Object *obj, Visitor *v, const char *name, void *opaque, Error **errp)
{
    int64_t value = S5L8940_MACHINE(obj)->backlight_level;

    visit_type_int(v, name, &value, errp);
}

static bool s5l8940_get_ring_switch(Object *obj, Error **errp)
{
    return S5L8940_MACHINE(obj)->ring_silent;
}

static void s5l8940_set_ring_switch(Object *obj, bool value, Error **errp)
{
    S5L8940_MACHINE(obj)->ring_silent = value;
    s5l8940_apply_ring_switch(S5L8940_MACHINE(obj));
}

static void s5l8940_instance_init(Object *obj)
{
    static const uint8_t wifi_mac[6] = { 0x02, 0x00, 0x00, 0x94, 0x00, 0x01 };   /* locally administered */

    memcpy(S5L8940_MACHINE(obj)->wifi_mac, wifi_mac, sizeof(wifi_mac));
    S5L8940_MACHINE(obj)->battery_level = 80;
    guest_pb_init(&S5L8940_MACHINE(obj)->pb, obj, "s5l8940");
    guest_pkg_init(&S5L8940_MACHINE(obj)->pkg, obj);
    S5L8940_MACHINE(obj)->agent = ipod_agent_new();
    ipod_agent_publish(S5L8940_MACHINE(obj)->agent);
}

static char *s5l8940_get_usb_tcp_addr(Object *obj, Error **errp)
{
    return g_strdup(S5L8940_MACHINE(obj)->usb_tcp_addr);
}

static char *s5l8940_get_wifi_mac(Object *obj, Error **errp)
{
    const uint8_t *m = S5L8940_MACHINE(obj)->wifi_mac;

    return g_strdup_printf("%02x:%02x:%02x:%02x:%02x:%02x", m[0], m[1], m[2], m[3], m[4], m[5]);
}

static void s5l8940_set_wifi_mac(Object *obj, const char *value, Error **errp)
{
    MACAddr mac;

    if (net_parse_macaddr(mac.a, value) < 0) {
        error_setg(errp, "wifi-mac must be a MAC address");
        return;
    }
    memcpy(S5L8940_MACHINE(obj)->wifi_mac, mac.a, sizeof(mac.a));
}

static void s5l8940_set_usb_tcp_addr(Object *obj, const char *value, Error **errp)
{
    S5L8940MachineState *s = S5L8940_MACHINE(obj);

    g_free(s->usb_tcp_addr);
    s->usb_tcp_addr = g_strdup(value);
}

static void s5l8940_instance_finalize(Object *obj)
{
    ipod_agent_publish(NULL);
    ipod_agent_free(S5L8940_MACHINE(obj)->agent);
    g_free(S5L8940_MACHINE(obj)->kboot_path);
    g_free(S5L8940_MACHINE(obj)->nand_path);
    g_free(S5L8940_MACHINE(obj)->nand_overlay);
    g_free(S5L8940_MACHINE(obj)->usb_tcp_addr);
}

static void s5l8940_class_init(ObjectClass *klass, const void *data)
{
    MachineClass *mc = MACHINE_CLASS(klass);

    mc->init = s5l8940_init;
    mc->max_cpus = S5L8940_MAX_CPUS;
    mc->default_cpus = 1;
    mc->default_cpu_type = ARM_CPU_TYPE_NAME("cortex-a9");
    mc->minimum_page_bits = 12;
    mc->default_ram_size = S5L8940_DRAM_SIZE;
    mc->no_cdrom = 1;
    mc->no_floppy = 1;
    mc->no_parallel = 1;

    object_class_property_add_str(klass, "kboot", s5l8940_get_kboot, s5l8940_set_kboot);
    object_class_property_set_description(klass, "kboot",
        "K48KBOOT bundle from tools/ios-prep (required)");
    object_class_property_add(klass, "battery-level", "int", s5l8940_get_battery_level, s5l8940_set_battery_level,
                              NULL, NULL);
    object_class_property_set_description(klass, "battery-level",
        "the gas gauge's state of charge, 0-100 (default 80); settable at run time over QMP qom-set");
    object_class_property_add(klass, "backlight", "int", s5l8940_get_backlight, NULL, NULL, NULL);
    object_class_property_set_description(klass, "backlight",
        "the panel backlight's level, 0-2047, as iOS last sent it over the DWI (0 until it has)");
    object_class_property_add_bool(klass, "ring-switch", s5l8940_get_ring_switch, s5l8940_set_ring_switch);
    object_class_property_set_description(klass, "ring-switch",
        "the ring/silent side switch at silent (default off: ring); settable at run time, Cmd+M flips it");
    object_class_property_add_str(klass, "nand", s5l8940_get_nand, s5l8940_set_nand);
    object_class_property_add_str(klass, "wifi-mac", s5l8940_get_wifi_mac, s5l8940_set_wifi_mac);
    object_class_property_set_description(klass, "wifi-mac", "the Wi-Fi chip's MAC address");
    object_class_property_add_str(klass, "usb-tcp-addr", s5l8940_get_usb_tcp_addr, s5l8940_set_usb_tcp_addr);
    object_class_property_set_description(klass, "usb-tcp-addr",
        "the host's usbmux bridge, host:port (tools/dev/usbmux_bridge.py; default port 1235); unset = "
        "IT_USB_TCP, else the built-in host that only enumerates");
    object_class_property_set_description(klass, "nand",
        "PPN page-store directory (geometry.json + ch<n>-ce<m>.pages, tools/ios-prep nand); blank chips if unset");
    object_class_property_add_str(klass, "nand-overlay", s5l8940_get_nand_overlay, s5l8940_set_nand_overlay);
    object_class_property_set_description(klass, "nand-overlay",
        "a directory for the guest's writes: nand= is then only read (s5l8940_iop.c)");
}

static const TypeInfo s5l8940_machine_info = {
    .name = TYPE_S5L8940_MACHINE,
    .parent = TYPE_MACHINE,
    .abstract = true,
    .class_size = sizeof(S5L8940MachineClass),
    .interfaces = arm_machine_interfaces,
    .instance_size = sizeof(S5L8940MachineState),
    .instance_init = s5l8940_instance_init,
    .instance_finalize = s5l8940_instance_finalize,
    .class_init = s5l8940_class_init,
};

/* One machine type per board. */
static void s5l8940_board_class_init(ObjectClass *klass, const void *data)
{
    const S5L8940Board *board = data;

    MACHINE_CLASS(klass)->desc = board->desc;
    S5L8940_MACHINE_CLASS(klass)->board = board;
}

static const TypeInfo s5l8940_board_types[] = {
    {
        .name = MACHINE_TYPE_NAME("iPhone-4S"),
        .parent = TYPE_S5L8940_MACHINE,
        .class_init = s5l8940_board_class_init,
        .class_data = &s5l8940_n94,
    }, {
        .name = MACHINE_TYPE_NAME("iPad-2"),
        .parent = TYPE_S5L8940_MACHINE,
        .class_init = s5l8940_board_class_init,
        .class_data = &s5l8940_k93,
    }, {
        .name = MACHINE_TYPE_NAME("iPad-2-2012"),
        .parent = TYPE_S5L8940_MACHINE,
        .class_init = s5l8940_board_class_init,
        .class_data = &s5l8940_k93a,
    }, {
        .name = MACHINE_TYPE_NAME("iPod-Touch-5G"),
        .parent = TYPE_S5L8940_MACHINE,
        .class_init = s5l8940_board_class_init,
        .class_data = &s5l8940_n78,
    }, {
        .name = MACHINE_TYPE_NAME("iPad-mini"),
        .parent = TYPE_S5L8940_MACHINE,
        .class_init = s5l8940_board_class_init,
        .class_data = &s5l8940_p105,
    }, {
        .name = MACHINE_TYPE_NAME("iPad-2-GSM"),
        .parent = TYPE_S5L8940_MACHINE,
        .class_init = s5l8940_board_class_init,
        .class_data = &s5l8940_k94,
    }, {
        .name = MACHINE_TYPE_NAME("iPad-2-CDMA"),
        .parent = TYPE_S5L8940_MACHINE,
        .class_init = s5l8940_board_class_init,
        .class_data = &s5l8940_k95,
    }, {
        .name = MACHINE_TYPE_NAME("iPad-mini-GSM"),
        .parent = TYPE_S5L8940_MACHINE,
        .class_init = s5l8940_board_class_init,
        .class_data = &s5l8940_p106,
    }, {
        .name = MACHINE_TYPE_NAME("iPad-mini-CDMA"),
        .parent = TYPE_S5L8940_MACHINE,
        .class_init = s5l8940_board_class_init,
        .class_data = &s5l8940_p107,
    },
};

static void s5l8940_machine_types(void)
{
    type_register_static(&s5l8940_machine_info);
    type_register_static_array(s5l8940_board_types, ARRAY_SIZE(s5l8940_board_types));
}

type_init(s5l8940_machine_types)
