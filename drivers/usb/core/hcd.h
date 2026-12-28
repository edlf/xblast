#ifndef USB_CORE_HCD_H_
#define USB_CORE_HCD_H_

/*
 * Copyright (c) 2001-2002 by David Brownell
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the
 * Free Software Foundation; either version 2 of the License, or (at your
 * option) any later version.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY
 * or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU General Public License
 * for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software Foundation,
 * Inc., 675 Mass Ave, Cambridge, MA 02139, USA.
 */

/* Internals of the USB code, for the files of core/ and the OHCI driver */

#include "linux/usb.h"

/* Registers of the controller */
#define readl(addr)     (*(volatile unsigned int *)(addr))
#define writel(b, addr) (*(volatile unsigned int *)(addr) = (b))

/* Everything the controller has to see is written to memory before going on */
#define wmb() __asm__ __volatile__("" : : : "memory")

/* The controller uses physical addresses: the CPU's without the top bits. */
static inline uint32_t dma_address(void *ptr) {
    return (unsigned int)ptr & 0xfffffff;
}

/* The only controller: what isn't specific to its hardware */
struct usb_hcd {
    int is_started; /* Since usb_hcd_start(), until usb_hcd_stop() */
    enum {
        USB_HCD_STOPPED, /* Nothing is used anymore */
        USB_HCD_RUNNING,
        USB_HCD_STOPPING, /* No new transfers */
        USB_HCD_DEAD,     /* Failed. usb_poll() still has to give everything back and to stop it. */
    } state;

    int                devnum_next;                               /* Next open device number in round-robin allocation */
    unsigned long      devmap[128 / (8 * sizeof(unsigned long))]; /* Device numbers in use */

    struct list_head   dev_list; /* Every device, the root hub included */
    struct usb_device *root_hub;
    struct urb        *rh_urb; /* status transfer of the root hub, NULL if none is waiting */
};

extern struct usb_hcd usb_hcd;

static inline bool    usb_hcd_is_running(void) {
    return usb_hcd.state == USB_HCD_RUNNING || usb_hcd.state == USB_HCD_STOPPING;
}

/* In milliseconds. A controller that takes longer to let go of something hangs. */
#define USB_HCD_UNLINK_TIMEOUT 1000

extern int  usb_hcd_start(void);
extern void usb_hcd_stop(void);

/* Handles everything the controller has done. Nothing happens without calling this, see usb_wait(). */
extern void usb_poll(void);

/* What's behind usb_submit_urb(), which checks the urb first */
extern int  usb_hcd_submit_urb(struct urb *urb);
extern void usb_hcd_giveback_urb(struct urb *urb);
extern void usb_hcd_endpoint_disable(struct usb_device *udev, int endpoint);

/* The hardware, see ohci-hcd.c */
extern int  ohci_start(void);
extern void ohci_stop(void);
extern void ohci_irq(void);
extern void ohci_disable(void);
extern void ohci_finish_unlinks(void);
extern int  ohci_urb_enqueue(struct urb *urb);
extern void ohci_urb_dequeue(struct urb *urb);
extern void ohci_endpoint_disable(struct usb_device *dev, int ep);
extern int  ohci_hub_status_data(char *buf);
extern int  ohci_hub_control(unsigned short typeReq, unsigned short wValue, unsigned short wIndex,
                             unsigned char *buf, unsigned short wLength);

/* -------------------------------------------------------------------------- */

/* Enumeration is only for the hub driver and the root hub */
extern int  usb_new_device(struct usb_device *dev);
extern void usb_connect(struct usb_device *dev);
extern void usb_disconnect(struct usb_device **);

extern int  usb_get_configuration(struct usb_device *dev);
extern void usb_destroy_configuration(struct usb_device *dev);

/* also for the hub driver, to reset a device */
extern int  usb_set_address(struct usb_device *dev);

/* use these only before the device's address has been set */
#define usb_snddefctrl(dev) ((PIPE_CONTROL << 30))


/*
 * Root hub
 */

#include "hub.h"

/* (shifted) direction/type/recipient from the USB 2.0 spec, table 9.2 */
#define DeviceRequest \
    ((USB_DIR_IN | USB_TYPE_STANDARD | USB_RECIP_DEVICE) << 8)
#define DeviceOutRequest \
    ((USB_DIR_OUT | USB_TYPE_STANDARD | USB_RECIP_DEVICE) << 8)


#define EndpointRequest \
    ((USB_DIR_IN | USB_TYPE_STANDARD | USB_RECIP_INTERFACE) << 8)
#define EndpointOutRequest \
    ((USB_DIR_OUT | USB_TYPE_STANDARD | USB_RECIP_INTERFACE) << 8)

/* class requests from the USB 2.0 hub spec, table 11-15 */
/* GetBusState and SetHubDescriptor are optional, omitted */
#define ClearHubFeature  (0x2000 | USB_REQ_CLEAR_FEATURE)
#define ClearPortFeature (0x2300 | USB_REQ_CLEAR_FEATURE)
#define GetHubDescriptor (0xa000 | USB_REQ_GET_DESCRIPTOR)
#define GetHubStatus     (0xa000 | USB_REQ_GET_STATUS)
#define GetPortStatus    (0xa300 | USB_REQ_GET_STATUS)
#define SetHubFeature    (0x2000 | USB_REQ_SET_FEATURE)
#define SetPortFeature   (0x2300 | USB_REQ_SET_FEATURE)


/*
 * Generic bandwidth allocation constants/support
 */
#define BitTime(bytecount) (7 * 8 * bytecount / 6) /* with integer truncation */
                                                   /* Trying not to use worst-case bit-stuffing
                                                              of (7/6 * 8 * bytecount) = 9.33 * bytecount */
                                                   /* bytecount = data payload byte count */

/*
 * Full/low speed bandwidth allocation constants/support.
 */
#define BW_HOST_DELAY   1000L /* nanoseconds */
#define BW_HUB_LS_SETUP 333L  /* nanoseconds */
                              /* 4 full-speed bit times (est.) */


extern long usb_calc_bus_time(int speed, int is_input, int bytecount);


#define usb_endpoint_halt(dev, ep, out) ((dev)->halted[out] |= (1 << (ep)))

#define usb_endpoint_out(ep_dir) (!((ep_dir) & USB_DIR_IN))

/* Both bitmaps of the hub descriptor, they are next to each other */
#define bitmap DeviceRemovable

#endif /* USB_CORE_HCD_H_ */
