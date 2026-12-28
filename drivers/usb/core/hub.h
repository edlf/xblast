#ifndef __LINUX_HUB_H
#define __LINUX_HUB_H

#include "linux/usb.h"

/*
 * Hub protocol and driver data structures.
 *
 * Some of these are known to the "virtual root hub" code
 * in host controller drivers.
 */
/*
 * Hub request types
 */

#define USB_RT_HUB  (USB_TYPE_CLASS | USB_RECIP_DEVICE)
#define USB_RT_PORT (USB_TYPE_CLASS | USB_RECIP_OTHER)

/*
 * Hub Class feature numbers
 * See USB 2.0 spec Table 11-17
 */
#define C_HUB_LOCAL_POWER  0
#define C_HUB_OVER_CURRENT 1

/*
 * Port feature numbers
 * See USB 2.0 spec Table 11-17
 */
#define USB_PORT_FEAT_ENABLE         1
#define USB_PORT_FEAT_SUSPEND        2
#define USB_PORT_FEAT_RESET          4
#define USB_PORT_FEAT_POWER          8
#define USB_PORT_FEAT_LOWSPEED       9
#define USB_PORT_FEAT_C_CONNECTION   16
#define USB_PORT_FEAT_C_ENABLE       17
#define USB_PORT_FEAT_C_SUSPEND      18
#define USB_PORT_FEAT_C_OVER_CURRENT 19
#define USB_PORT_FEAT_C_RESET        20

/*
 * Hub Status and Hub Change results
 * See USB 2.0 spec Table 11-19 and Table 11-20
 */
struct usb_port_status {
    uint16_t wPortStatus;
    uint16_t wPortChange;
} __attribute__((packed));

/*
 * wPortStatus bit field
 * See USB 2.0 spec Table 11-21
 */
#define USB_PORT_STAT_CONNECTION 0x0001
#define USB_PORT_STAT_ENABLE     0x0002
#define USB_PORT_STAT_RESET      0x0010
#define USB_PORT_STAT_LOW_SPEED  0x0200

/*
 * wPortChange bit field
 * See USB 2.0 spec Table 11-22
 * Bits 0 to 4 shown, bits 5 to 15 are reserved
 */
#define USB_PORT_STAT_C_CONNECTION  0x0001
#define USB_PORT_STAT_C_ENABLE      0x0002
#define USB_PORT_STAT_C_SUSPEND     0x0004
#define USB_PORT_STAT_C_OVERCURRENT 0x0008
#define USB_PORT_STAT_C_RESET       0x0010

/*
 * wHubCharacteristics (masks)
 * See USB 2.0 spec Table 11-13, offset 3
 */
#define HUB_CHAR_LPSM     0x0003 /* D1 .. D0 */
#define HUB_CHAR_COMPOUND 0x0004 /* D2       */
#define HUB_CHAR_OCPM     0x0018 /* D4 .. D3 */
#define HUB_CHAR_PORTIND  0x0080 /* D7       */

struct usb_hub_status {
    uint16_t wHubStatus;
    uint16_t wHubChange;
} __attribute__((packed));

/*
 * Hub Status & Hub Change bit masks
 * See USB 2.0 spec Table 11-19 and Table 11-20
 * Bits 0 and 1 for wHubStatus and wHubChange
 * Bits 2 to 15 are reserved for both
 */
#define HUB_STATUS_LOCAL_POWER 0x0001
#define HUB_STATUS_OVERCURRENT 0x0002
#define HUB_CHANGE_LOCAL_POWER 0x0001
#define HUB_CHANGE_OVERCURRENT 0x0002


/*
 * Hub descriptor
 * See USB 2.0 spec Table 11-13
 */

#define USB_DT_HUB (USB_TYPE_CLASS | 0x09)

struct usb_hub_descriptor {
    uint8_t  bDescLength;
    uint8_t  bDescriptorType;
    uint8_t  bNbrPorts;
    uint16_t wHubCharacteristics;
    uint8_t  bPwrOn2PwrGood;
    uint8_t  bHubContrCurrent;
    /* add 1 bit for hub status change; round to bytes */
    uint8_t  DeviceRemovable[(USB_MAXCHILDREN + 1 + 7) / 8];
    uint8_t  PortPwrCtrlMask[(USB_MAXCHILDREN + 1 + 7) / 8];
} __attribute__((packed));

struct usb_device;

struct usb_hub {
    struct usb_interface *intf; /* the "real" device */
    struct urb           *urb;  /* for interrupt polling pipe */

    /* buffer for urb ... 1 bit each for hub and children, rounded up */
    char (*buffer)[(USB_MAXCHILDREN + 1 + 7) / 8];
    uint32_t buffer_dma; /* DMA address for buffer */
    union {
        struct usb_hub_status  hub;
        struct usb_port_status port;
    }                         *status; /* buffer for status reports */

    int                        error;   /* last reported error */
    int                        nerrors; /* track consecutive errors */

    struct list_head           event_list; /* hubs w/data or errs ready */

    struct usb_hub_descriptor *descriptor; /* class descriptor */
};

#endif /* __LINUX_HUB_H */
