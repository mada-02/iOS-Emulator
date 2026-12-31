/*
 * A Broadcom BCM4330 or BCM4334 on HSIC (USB between chips): the Wi-Fi of the iPhone 4S, and of the iPod touch 5 and iPad
 * mini, on the EHCI's port 3 (DT usb-ehci/wlan). This is the USB half: the boot ROM that takes the firmware, then the pipes the firmware
 * serves. The firmware itself (CDC commands, events, the access point, the network backend) is the SDIO
 * dongle's, ipod_touch_sdio.c, which the machine makes without its SDIO bus and links here as "dongle".
 *
 * What AppleBCMWLANBusInterfaceHSIC expects (read off 10B329, text 0x8070b000; the protocol is Broadcom's own,
 * the one Linux' brcmfmac speaks over USB):
 *
 *   Power       A GPIO of the PMU's is the chip's reset, high to run. Out of it the chip raises DEVICE_READY (5.x's
 *               driver waits for that), and from then on follows HOST_READY: raised, it connects; dropped, it leaves
 *               the bus and lowers DEVICE_READY until HOST_READY is back.
 *   Boot ROM    Control reads of the vendor type (0xc1): GETVER names the chip, RDHW reads its registers (the
 *               OTP: which module this is), GETSTATE follows the download. The image, a TRX header, the firmware
 *               and its NVRAM text, goes out on the bulk pipe; GO starts it.
 *   Firmware    GETVER now answers BCM_POSTBOOT_CHIP. A CDC command arrives as a class request (0x21), an
 *               8-byte notification on the interrupt pipe says its answer is ready, and a class read (0xa1)
 *               takes it. The bulk pipes carry BDC frames both ways, events among them.
 */
#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qemu/log.h"
#include "qemu/module.h"
#include "hw/arm/bcm43xx_usb.h"
#include "hw/arm/ipod_touch_sdio.h"
#include "hw/core/irq.h"
#include "hw/core/qdev-properties.h"
#include "hw/usb/usb.h"
#include "hw/usb/desc.h"
#include "migration/vmstate.h"
#include "trace.h"

OBJECT_DECLARE_SIMPLE_TYPE(BCM43xxUSBState, BCM43XX_USB)

/* The boot ROM's requests (brcmfmac's DL_*) and its states. */
#define DL_GETSTATE     0x00
#define DL_GO           0x02
#define DL_START        0x03
#define DL_REBOOT       0x04
#define DL_GETVER       0x05
#define DL_RDHW         0x10            /* and RDHW16, RDHW8 above it: {command, address, length, data} back */
#define DL_RDHW16       0x11
#define DL_RDHW8        0x12

#define DL_WAITING      0
#define DL_READY        1
#define DL_RUNNABLE     4

#define BCM_POSTBOOT_CHIP   0xa123      /* GETVER's chip and revision once firmware runs */
#define BCM_POSTBOOT_REV    1

#define TRX_MAGIC       0x30524448      /* "HDR0", then the image's length, the header's included */
#define TRX_HEAD        8

/*
 * The OTP, 16-bit words: the module's CIS lies from BCM_OTP_CIS on, and two of the words before it say where it
 * starts and ends (offsets in bits, hence the shift). The end follows the start.
 */
#define BCM_OTP_BASE    0x18000800
#define BCM_OTP_CIS     0x40
#define BCM_OTP_SIZE    0x140
#define BCM_OTP_SHIFT   3

#define EP_INTR         1
#define EP_BULK_IN      2
#define EP_BULK_OUT     3
#define NOTIFY_LEN      8
#define FRAMES_MAX      128             /* received frames waiting for the host; beyond them, frames drop */

/* What the driver tells the chips apart by, before its firmware runs. */
typedef struct BCM43xxChip {
    uint32_t id, rev;                   /* GETVER's */
    uint32_t otp_start;                 /* where the OTP says the CIS starts */
    const USBDesc *desc;
} BCM43xxChip;

struct BCM43xxUSBState {
    USBDevice parent_obj;

    IPodTouchSDIOState *dongle;         /* its chip's prodid picks the BCM43xxChip */
    const BCM43xxChip *chip;
    qemu_irq device_ready;
    USBEndpoint *intr, *bulk_in;

    bool powered;                       /* the reset line is high */
    bool host_ready;
    bool announcing;                    /* out of reset, before the host's first HOST_READY */
    bool running;                       /* the firmware was started */
    uint32_t image_len;                 /* the TRX's, 0 until its header came */
    uint32_t received;                  /* bytes of it so far */
    uint8_t head[TRX_HEAD];
    uint32_t notifications;             /* answers the host hasn't been told about */
    GQueue *answers;                    /* CDC answers: SDPCMFrame */
    GQueue *frames;                     /* BDC frames for the host: SDPCMFrame */
};

/* --- descriptors ----------------------------------------------------------- */

enum { STR_MANUFACTURER = 1, STR_PRODUCT, STR_SERIAL };

static const USBDescStrings bcm_strings = {
    [STR_MANUFACTURER] = "Broadcom",
    [STR_PRODUCT]      = "Remote Download Wireless Adapter",
    [STR_SERIAL]       = "000000000001",
};

static const USBDescIface bcm_iface = {
    .bInterfaceNumber = 0,
    .bNumEndpoints = 3,
    .bInterfaceClass = USB_CLASS_VENDOR_SPEC,
    .bInterfaceSubClass = 2,
    .bInterfaceProtocol = 0xff,
    .eps = (USBDescEndpoint[]) {
        { .bEndpointAddress = USB_DIR_IN | EP_INTR, .bmAttributes = USB_ENDPOINT_XFER_INT,
          .wMaxPacketSize = 16, .bInterval = 4 },
        { .bEndpointAddress = USB_DIR_IN | EP_BULK_IN, .bmAttributes = USB_ENDPOINT_XFER_BULK,
          .wMaxPacketSize = 512 },
        { .bEndpointAddress = USB_DIR_OUT | EP_BULK_OUT, .bmAttributes = USB_ENDPOINT_XFER_BULK,
          .wMaxPacketSize = 512 },
    },
};

static const USBDescDevice bcm_device = {
    .bcdUSB = 0x0200,
    .bDeviceClass = USB_CLASS_VENDOR_SPEC,
    .bMaxPacketSize0 = 64,
    .bNumConfigurations = 1,
    .confs = (USBDescConfig[]) {
        {
            .bNumInterfaces = 1,
            .bConfigurationValue = 1,
            .bmAttributes = USB_CFG_ATT_ONE | USB_CFG_ATT_SELFPOWER | USB_CFG_ATT_WAKEUP,
            .bMaxPower = 0,
            .nif = 1,
            .ifs = &bcm_iface,
        },
    },
};

#define BCM_DESC(product) {                 \
    .id = {                                 \
        .idVendor = 0x0a5c,                 \
        .idProduct = product,               \
        .bcdDevice = 0x0001,                \
        .iManufacturer = STR_MANUFACTURER,  \
        .iProduct = STR_PRODUCT,            \
        .iSerialNumber = STR_SERIAL,        \
    },                                      \
    .high = &bcm_device,                    \
    .str = bcm_strings,                     \
}

static const USBDesc bcm4330_desc = BCM_DESC(0xbd19), bcm4334_desc = BCM_DESC(0xbd1a);

static const BCM43xxChip bcm_chips[] = {
    { 0x4330, 4, 0x18000828, &bcm4330_desc },       /* rev 4 is the B2 */
    { 0x4334, 5, 0x18000838, &bcm4334_desc },
};

/* --- frame queues ---------------------------------------------------------- */

static void bcm_free_frame(gpointer p)
{
    SDPCMFrame *f = p;

    g_free(f->data);
    g_free(f);
}

static void bcm_queue(GQueue *q, const uint8_t *data, uint32_t len)
{
    SDPCMFrame *f = g_new0(SDPCMFrame, 1);

    f->data = g_memdup2(data, len);
    f->len = len;
    g_queue_push_tail(q, f);
}

/* What the dongle's firmware sends: command answers on the control channel, everything else on the bulk pipe. */
static void bcm_dongle_send(void *opaque, uint8_t channel, const uint8_t *data, uint32_t len)
{
    BCM43xxUSBState *s = opaque;

    if (!len) {
        return;
    }
    if (channel == SDPCM_CONTROL_CHANNEL) {
        bcm_queue(s->answers, data, len);
        s->notifications++;
        usb_wakeup(s->intr, 0);
    } else if (g_queue_get_length(s->frames) < FRAMES_MAX) {
        bcm_queue(s->frames, data, len);
        usb_wakeup(s->bulk_in, 0);
    }
}

/* --- power ------------------------------------------------------------------ */

/* Back in the boot ROM: no firmware, nothing queued. */
static void bcm_restart(BCM43xxUSBState *s)
{
    s->running = false;
    s->image_len = s->received = 0;
    s->notifications = 0;
    g_queue_clear_full(s->answers, bcm_free_frame);
    g_queue_clear_full(s->frames, bcm_free_frame);
    device_cold_reset(DEVICE(s->dongle));
}

/* On the bus while the chip runs and the host wants it. */
static void bcm_update_link(BCM43xxUSBState *s)
{
    USBDevice *dev = USB_DEVICE(s);
    bool on = s->powered && s->host_ready;

    trace_bcm43xx_usb_link(s->powered, s->host_ready, s->running);
    qemu_set_irq(s->device_ready, on || (s->powered && s->announcing));
    if (on && !dev->attached) {
        usb_device_attach(dev, &error_abort);
    } else if (!on && dev->attached) {
        usb_device_detach(dev);
    }
}

static void bcm_reset_line(void *opaque, int n, int level)
{
    BCM43xxUSBState *s = opaque;

    if (s->powered != !!level) {
        s->powered = s->announcing = level;
        if (!level) {
            bcm_restart(s);
        }
        bcm_update_link(s);
    }
}

static void bcm_host_ready(void *opaque, int n, int level)
{
    BCM43xxUSBState *s = opaque;

    if (s->host_ready != !!level) {
        s->host_ready = level;
        s->announcing &= !level;
        bcm_update_link(s);
    }
}

/* --- the control pipe ------------------------------------------------------- */

static uint32_t bcm_download_state(BCM43xxUSBState *s)
{
    if (!s->image_len) {
        return DL_WAITING;
    }
    return s->received < s->image_len ? DL_READY : DL_RUNNABLE;
}

/* A chip register, as far as the driver reads them before the firmware runs. The OTP is the dongle's CIS. */
static uint32_t bcm_read_register(BCM43xxUSBState *s, uint32_t addr)
{
    uint32_t at = addr - BCM_OTP_BASE - BCM_OTP_CIS;

    if (addr == s->chip->otp_start) {
        return BCM_OTP_CIS << BCM_OTP_SHIFT;
    }
    if (addr == s->chip->otp_start + 2) {
        return (BCM_OTP_CIS + BCM_OTP_SIZE) << BCM_OTP_SHIFT;
    }
    return at < BCM_OTP_SIZE ? lduw_le_p(&s->dongle->registers[CIS_COMMON_OFFSET + at]) : 0;
}

/* The boot ROM's requests, which running firmware goes on answering as far as GETVER. */
static int bcm_boot_request(BCM43xxUSBState *s, int request, uint32_t addr, uint8_t *data)
{
    uint32_t value;

    switch (request) {
    case DL_GETVER:
        stl_le_p(data, s->running ? BCM_POSTBOOT_CHIP : s->chip->id);
        stl_le_p(data + 4, s->running ? BCM_POSTBOOT_REV : s->chip->rev);
        return 8;
    case DL_START:
        s->image_len = s->received = 0;
        break;
    case DL_GO:
        if (bcm_download_state(s) == DL_RUNNABLE) {
            s->running = true;
            ipod_touch_sdio_usb_start(s->dongle);
        }
        break;
    case DL_REBOOT:
        bcm_restart(s);
        break;
    case DL_GETSTATE:
        break;
    case DL_RDHW:
    case DL_RDHW16:
    case DL_RDHW8:
        value = bcm_read_register(s, addr);
        stl_le_p(data, request);
        stl_le_p(data + 4, addr);
        stl_le_p(data + 8, 4 >> (request - DL_RDHW));
        stl_le_p(data + 12, value);
        trace_bcm43xx_usb_register(addr, value);
        return 16;
    default:
        qemu_log_mask(LOG_UNIMP, "bcm43xx_usb: boot request 0x%02x (0x%08x)\n", request, addr);
        return 0;
    }
    stl_le_p(data, bcm_download_state(s));
    stl_le_p(data + 4, s->received);
    return 8;
}

static void bcm_handle_control(USBDevice *dev, USBPacket *p, int request, int value, int index, int length,
                               uint8_t *data)
{
    BCM43xxUSBState *s = BCM43XX_USB(dev);
    SDPCMFrame *answer;
    int n = 0;

    if (usb_desc_handle_control(dev, p, request, value, index, length, data) >= 0) {
        return;
    }
    trace_bcm43xx_usb_control(request, value, index, length);
    switch (request >> 8) {
    case USB_DIR_IN | USB_TYPE_VENDOR | USB_RECIP_INTERFACE:
        n = bcm_boot_request(s, request & 0xff, value | index << 16, data);
        break;
    case USB_DIR_OUT | USB_TYPE_CLASS | USB_RECIP_INTERFACE:
        ipod_touch_sdio_usb_control(s->dongle, data, length);
        break;
    case USB_DIR_IN | USB_TYPE_CLASS | USB_RECIP_INTERFACE:
        answer = g_queue_pop_head(s->answers);
        if (answer) {
            n = MIN(answer->len, sizeof(dev->data_buf));
            memcpy(data, answer->data, n);
            bcm_free_frame(answer);
        }
        break;
    default:
        qemu_log_mask(LOG_UNIMP, "bcm43xx_usb: request 0x%04x value 0x%x index 0x%x length %d\n",
                      request, value, index, length);
        p->status = USB_RET_STALL;
        return;
    }
    p->actual_length = MIN(n, length);
}

/* --- the other pipes --------------------------------------------------------- */

/* A piece of the firmware image. Only the TRX header's length matters: nothing here runs the rest. */
static void bcm_download(BCM43xxUSBState *s, const uint8_t *data, uint32_t len)
{
    for (uint32_t i = 0; i < len && s->received + i < TRX_HEAD; i++) {
        s->head[s->received + i] = data[i];
    }
    s->received += len;
    if (!s->image_len && s->received >= TRX_HEAD) {
        if (ldl_le_p(s->head) != TRX_MAGIC) {
            qemu_log_mask(LOG_GUEST_ERROR, "bcm43xx_usb: not a TRX image: 0x%08x\n", ldl_le_p(s->head));
            s->received = 0;
            return;
        }
        s->image_len = ldl_le_p(s->head + 4);
    }
    trace_bcm43xx_usb_download(s->received, s->image_len);
}

static void bcm_handle_data(USBDevice *dev, USBPacket *p)
{
    static const uint8_t response_available[NOTIFY_LEN] = { 0x01 };    /* the driver checks this byte */
    BCM43xxUSBState *s = BCM43XX_USB(dev);
    g_autofree uint8_t *out = NULL;
    SDPCMFrame *f;
    size_t n = p->iov.size;

    switch (p->pid << 8 | p->ep->nr) {
    case USB_TOKEN_IN << 8 | EP_INTR:
        if (!s->notifications) {
            p->status = USB_RET_NAK;
            return;
        }
        s->notifications--;
        usb_packet_copy(p, (void *)response_available, MIN(n, NOTIFY_LEN));
        return;
    case USB_TOKEN_IN << 8 | EP_BULK_IN:
        f = g_queue_peek_head(s->frames);
        if (!f) {
            p->status = USB_RET_NAK;
            return;
        }
        n = MIN(n, f->len - f->read_off);
        usb_packet_copy(p, f->data + f->read_off, n);
        f->read_off += n;
        /* A frame that fills its last packet isn't over for the host yet: an empty one ends it. */
        if (f->read_off == f->len && (n < p->ep->max_packet_size || n % p->ep->max_packet_size)) {
            bcm_free_frame(g_queue_pop_head(s->frames));
        }
        return;
    case USB_TOKEN_OUT << 8 | EP_BULK_OUT:
        if (!n) {
            return;
        }
        out = g_malloc(n);
        usb_packet_copy(p, out, n);
        if (s->running) {
            ipod_touch_sdio_usb_data(s->dongle, out, n);
        } else {
            bcm_download(s, out, n);
        }
        return;
    default:
        p->status = USB_RET_STALL;
    }
}

/* --- the device ------------------------------------------------------------- */

static void bcm_realize(USBDevice *dev, Error **errp)
{
    BCM43xxUSBState *s = BCM43XX_USB(dev);

    if (!s->dongle) {
        error_setg(errp, "bcm43xx-usb needs its dongle");
        return;
    }
    for (int i = 0; i < ARRAY_SIZE(bcm_chips); i++) {
        if (bcm_chips[i].id == s->dongle->chip.prodid) {
            s->chip = &bcm_chips[i];
        }
    }
    if (!s->chip) {
        error_setg(errp, "bcm43xx-usb has no chip 0x%x", s->dongle->chip.prodid);
        return;
    }
    dev->usb_desc = s->chip->desc;
    dev->auto_attach = 0;               /* the host's HOST_READY connects it */
    usb_desc_init(dev);
    s->intr = usb_ep_get(dev, USB_TOKEN_IN, EP_INTR);
    s->bulk_in = usb_ep_get(dev, USB_TOKEN_IN, EP_BULK_IN);
    s->dongle->usb = s;
    s->dongle->usb_send = bcm_dongle_send;
}

static void bcm_init(Object *obj)
{
    BCM43xxUSBState *s = BCM43XX_USB(obj);

    s->answers = g_queue_new();
    s->frames = g_queue_new();
    qdev_init_gpio_in_named(DEVICE(obj), bcm_reset_line, "reset", 1);
    qdev_init_gpio_in_named(DEVICE(obj), bcm_host_ready, "host-ready", 1);
    qdev_init_gpio_out_named(DEVICE(obj), &s->device_ready, "device-ready", 1);
}

/*
 * QEMU saves a USB device's address and state, but not its speed and configuration, which the endpoints' packet
 * sizes come from: they are set again as the host did.
 */
static int bcm_post_load(void *opaque, int version_id)
{
    USBDevice *dev = opaque;
    int configuration = dev->configuration;

    if (dev->attached) {
        dev->speed = USB_SPEED_HIGH;
        usb_desc_attach(dev);
        usb_desc_handle_control(dev, NULL, DeviceOutRequest | USB_REQ_SET_CONFIGURATION, configuration, 0, 0, NULL);
    }
    return 0;
}

static bool bcm_frames_needed(void *opaque, int version_id)
{
    return true;
}

static const VMStateDescription vmstate_bcm = {
    .name = TYPE_BCM43XX_USB,
    .version_id = 1,
    .minimum_version_id = 1,
    .post_load = bcm_post_load,
    .fields = (const VMStateField[]) {
        VMSTATE_USB_DEVICE(parent_obj, BCM43xxUSBState),
        VMSTATE_INT32(parent_obj.configuration, BCM43xxUSBState),
        VMSTATE_BOOL(powered, BCM43xxUSBState),
        VMSTATE_BOOL(host_ready, BCM43xxUSBState),
        VMSTATE_BOOL(announcing, BCM43xxUSBState),
        VMSTATE_BOOL(running, BCM43xxUSBState),
        VMSTATE_UINT32(image_len, BCM43xxUSBState),
        VMSTATE_UINT32(received, BCM43xxUSBState),
        VMSTATE_UINT8_ARRAY(head, BCM43xxUSBState, TRX_HEAD),
        VMSTATE_UINT32(notifications, BCM43xxUSBState),
        VMSTATE_SINGLE_TEST(answers, BCM43xxUSBState, bcm_frames_needed, 1, vmstate_sdio_frames, GQueue *),
        VMSTATE_SINGLE_TEST(frames, BCM43xxUSBState, bcm_frames_needed, 1, vmstate_sdio_frames, GQueue *),
        VMSTATE_END_OF_LIST()
    },
};

static const Property bcm_props[] = {
    DEFINE_PROP_LINK("dongle", BCM43xxUSBState, dongle, TYPE_IPOD_TOUCH_SDIO, IPodTouchSDIOState *),
};

static void bcm_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    USBDeviceClass *uc = USB_DEVICE_CLASS(klass);

    uc->realize = bcm_realize;
    uc->product_desc = "Broadcom Wi-Fi on HSIC";
    uc->handle_attach = usb_desc_attach;
    uc->handle_control = bcm_handle_control;
    uc->handle_data = bcm_handle_data;
    dc->vmsd = &vmstate_bcm;
    dc->user_creatable = false;
    device_class_set_props(dc, bcm_props);
}

static const TypeInfo bcm_info = {
    .name = TYPE_BCM43XX_USB,
    .parent = TYPE_USB_DEVICE,
    .instance_size = sizeof(BCM43xxUSBState),
    .instance_init = bcm_init,
    .class_init = bcm_class_init,
};

static void bcm_register_types(void)
{
    type_register_static(&bcm_info);
}

type_init(bcm_register_types)
