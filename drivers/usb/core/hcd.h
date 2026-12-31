// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef USB_CORE_HCD_H_
#define USB_CORE_HCD_H_

/*
 * Copyright (c) 2001-2002 by David Brownell
 */

/* Internals of the USB code, for the files of core/ and the OHCI driver */

#include "usb.h"
#include <stdbool.h>

/* Registers of the controller */
#define readl(addr)     (*(volatile uint32_t*)(addr))
#define writel(b, addr) (*(volatile uint32_t*)(addr) = (b))

/* Everything the controller has to see is written to memory before going on */
#define wmb() __asm__ __volatile__("" : : : "memory")

/* The controller uses physical addresses: the CPU's without the top bits. */
static inline uint32_t dma_address(const void* ptr) {
    return (uint32_t)ptr & 0xfffffff;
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

    int                next_address;         /* For the next device, if nothing uses it */
    bool               is_address_used[128]; /* 0 is for new devices */

    struct list_head   dev_list; /* Every device, the root hub included */
    struct usb_device* root_hub;
    struct urb*        rh_urb; /* status transfer of the root hub, NULL if none is waiting */
};

extern struct usb_hcd usb_hcd;

static inline bool    usb_hcd_is_running(void) {
    return usb_hcd.state == USB_HCD_RUNNING || usb_hcd.state == USB_HCD_STOPPING;
}

/* In milliseconds. A controller that takes longer to let go of something hangs. */
#define USB_HCD_UNLINK_TIMEOUT 1000

extern int                usb_hcd_start(void);
extern void               usb_hcd_stop(void);
extern void               usb_hcd_cancel(void);

/* Handles everything the controller has done. Nothing happens without calling this, see usb_wait(). */
extern void               usb_poll(void);

/* usb_wait() for the code that manages the controller */
extern void               usb_hcd_wait(int ms, const int* done);

/* Lets some time pass, see BootUSB.c. Returns how many milliseconds. */
extern int                usb_pause(bool is_long);

/* What's behind usb_submit_urb(), which checks the urb first */
extern int                usb_hcd_submit_urb(struct urb* urb);
extern void               usb_hcd_giveback_urb(struct urb* urb);
extern void               usb_hcd_endpoint_disable(struct usb_device* udev, int endpoint);

/* The hardware, see ohci-hcd.c */
extern int                ohci_start(void);
extern void               ohci_stop(void);
extern void               ohci_handle_events(void);
extern void               ohci_disable(void);
extern void               ohci_finish_unlinks(void);
extern int                ohci_urb_enqueue(struct urb* urb);
extern void               ohci_urb_dequeue(struct urb* urb);
extern void               ohci_endpoint_disable(struct usb_device* dev, int endpoint);
extern int                ohci_hub_status_data(uint8_t* buf);
extern int                ohci_hub_control(uint16_t request, uint16_t value, uint16_t index, uint8_t* buf);

/* -------------------------------------------------------------------------- */

/* The parts of the USB code. Only the hub driver and the root hub may add and remove devices. */
extern void               usb_init(void);
extern void               usb_hub_init(void);

/* To be called regularly by the main loop, these wait */
extern void               usb_hub_events(void);
extern void               usb_restart_stalled(void);

extern struct usb_device* usb_alloc_dev(struct usb_device* parent);
extern void               usb_free_dev(struct usb_device* dev);
extern void               usb_choose_address(struct usb_device* dev);
extern int                usb_set_address(struct usb_device* dev);
extern int                usb_new_device(struct usb_device* dev);
extern void               usb_disconnect(struct usb_device** pdev);

extern int                usb_read_configurations(struct usb_device* dev);
extern void               usb_free_configurations(const struct usb_device* dev);

/* use this only before the device's address has been set */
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


/* class requests from the USB 2.0 hub spec, table 11-15 */
/* GetBusState and SetHubDescriptor are optional, omitted */
#define ClearHubFeature  (0x2000 | USB_REQ_CLEAR_FEATURE)
#define ClearPortFeature (0x2300 | USB_REQ_CLEAR_FEATURE)
#define GetHubDescriptor (0xa000 | USB_REQ_GET_DESCRIPTOR)
#define GetHubStatus     (0xa000 | USB_REQ_GET_STATUS)
#define GetPortStatus    (0xa300 | USB_REQ_GET_STATUS)
#define SetPortFeature   (0x2300 | USB_REQ_SET_FEATURE)


/* How long a packet of an interrupt endpoint takes, in nanoseconds */
extern int32_t usb_calc_bus_time(int speed, int is_input, int bytecount);

#define usb_endpoint_out(ep_dir) (!((ep_dir) & USB_DIR_IN))

/* The controller stops an endpoint that stalls, until usb_clear_halt() */
static inline bool usb_endpoint_is_halted(const struct usb_device* dev, int ep, int is_out) {
    return (dev->halted[is_out] & 1 << ep) != 0;
}

static inline void usb_endpoint_set_halted(struct usb_device* dev, int ep, int is_out) {
    dev->halted[is_out] |= 1 << ep;
}

#endif /* USB_CORE_HCD_H_ */
