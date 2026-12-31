// SPDX-License-Identifier: GPL-2.0-only

#ifndef __LINUX_HUB_H
#define __LINUX_HUB_H

#include "usb.h"

/* Also used by the emulated root hub, see hcd.c and ohci-hub.c */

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
#define USB_PORT_FEAT_RESET          4
#define USB_PORT_FEAT_POWER          8
#define USB_PORT_FEAT_C_CONNECTION   16
#define USB_PORT_FEAT_C_ENABLE       17
#define USB_PORT_FEAT_C_SUSPEND      18
#define USB_PORT_FEAT_C_OVER_CURRENT 19
#define USB_PORT_FEAT_C_RESET        20

/*
 * Status of a hub or of one of its ports. The bits of change are set when the
 * same bit of status did, until they are cleared.
 * See USB 2.0 spec Table 11-19 to Table 11-22
 */
struct usb_hub_status {
    uint16_t status;
    uint16_t change;
} __attribute__((packed));

/*
 * Status of a port
 * See USB 2.0 spec Table 11-21
 */
#define USB_PORT_STAT_CONNECTION 0x0001
#define USB_PORT_STAT_ENABLE     0x0002
#define USB_PORT_STAT_RESET      0x0010
#define USB_PORT_STAT_LOW_SPEED  0x0200

/*
 * Changes of a port
 * See USB 2.0 spec Table 11-22
 * Bits 0 to 4 shown, bits 5 to 15 are reserved
 */
#define USB_PORT_STAT_C_CONNECTION  0x0001
#define USB_PORT_STAT_C_ENABLE      0x0002
#define USB_PORT_STAT_C_SUSPEND     0x0004
#define USB_PORT_STAT_C_OVERCURRENT 0x0008
#define USB_PORT_STAT_C_RESET       0x0010

/*
 * Changes of the hub itself
 * See USB 2.0 spec Table 11-20
 */
#define HUB_CHANGE_LOCAL_POWER 0x0001
#define HUB_CHANGE_OVERCURRENT 0x0002


/*
 * Hub descriptor
 * See USB 2.0 spec Table 11-13
 */

#define USB_DT_HUB (USB_TYPE_CLASS | 0x09)

/* wHubCharacteristics */
#define HUB_CHAR_PORT_POWER       0x0001 /* Each port is switched on by itself */
#define HUB_CHAR_PORT_OVERCURRENT 0x0008 /* It can tell which port had an overcurrent */
#define HUB_CHAR_NO_OVERCURRENT   0x0010 /* It doesn't notice an overcurrent */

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

/* A hub in use */
struct usb_hub {
    struct usb_interface*     intf;
    struct usb_hub_descriptor descriptor;

    /* The transfer that tells which ports changed: a bit for the hub, then one for each port */
    struct urb*               urb;
    uint8_t                   changes[(1 + USB_MAXCHILDREN + 7) / 8];

    struct usb_hub_status     status; /* The last one that was asked for */

    int                       nerrors;    /* Of the transfer above, in a row */
    int                       error;      /* It has to be reset because of this one, 0 if not */
    struct list_head          event_list; /* In hub_event_list, if usb_hub_events() has to look at it */
};

#endif /* __LINUX_HUB_H */
