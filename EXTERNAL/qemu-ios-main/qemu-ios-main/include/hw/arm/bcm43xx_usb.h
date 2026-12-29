#ifndef HW_ARM_BCM43XX_USB_H
#define HW_ARM_BCM43XX_USB_H

/*
 * A Broadcom Wi-Fi chip on HSIC (hw/arm/bcm43xx_usb.c). Its firmware half is an ipodtouch.sdio, the "dongle"
 * link. Named GPIOs: in "reset" (high runs the chip) and "host-ready", out "device-ready".
 */
#define TYPE_BCM43XX_USB "bcm43xx-usb"

#endif
