/*
 * (C) Copyright Linus Torvalds 1999
 * (C) Copyright Johannes Erdfelt 1999-2001
 * (C) Copyright Andreas Gal 1999
 * (C) Copyright Gregory P. Smith 1999
 * (C) Copyright Deti Fliegl 1999
 * (C) Copyright Randy Dunlap 2000
 * (C) Copyright David Brownell 2000-2002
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

#include "string.h"
#include "usb.h"

#include "hcd.h"
#include <stdbool.h>


/*
 * What the USB code does with the controller, apart from what depends on its
 * hardware. That's in ohci-hcd.c.
 *
 * It keeps track of devices and urbs, starts and stops the controller, and
 * emulates the root hub: its ports are handled by the same driver as the ones
 * of any other hub.
 *
 * Contributors of ideas or unattributed patches include: David Brownell,
 * Roman Weissgaerber, Rory Bolt, Greg Kroah-Hartman, ...
 */

struct usb_hcd       usb_hcd;

/*
 * Root hub
 */


/* no usb 2.0 root hub "device qualifier" descriptor: one speed only */

/* usb 1.1 root hub device descriptor */
static const uint8_t usb11_rh_dev_descriptor[18] = {
    0x12,       /*  uint8_t  bLength; */
    0x01,       /*  uint8_t  bDescriptorType; Device */
    0x10, 0x01, /*  uint16_t bcdUSB; v1.1 */

    0x09, /*  uint8_t  bDeviceClass; HUB_CLASSCODE */
    0x00, /*  uint8_t  bDeviceSubClass; */
    0x00, /*  uint8_t  bDeviceProtocol; [ low/full speeds only ] */
    0x08, /*  uint8_t  bMaxPacketSize0; 8 Bytes */

    0x00, 0x00, /*  uint16_t idVendor; */
    0x00, 0x00, /*  uint16_t idProduct; */
    0x05, 0x02, /*  uint16_t bcdDevice */

    0x00, /*  uint8_t  iManufacturer; */
    0x00, /*  uint8_t  iProduct; */
    0x00, /*  uint8_t  iSerialNumber; */
    0x01  /*  uint8_t  bNumConfigurations; */
};


/* Configuration descriptors for our root hubs */

static const uint8_t fs_rh_config_descriptor[] = {

    /* one configuration */
    0x09,       /*  uint8_t  bLength; */
    0x02,       /*  uint8_t  bDescriptorType; Configuration */
    0x19, 0x00, /*  uint16_t wTotalLength; */
    0x01,       /*  uint8_t  bNumInterfaces; (1) */
    0x01,       /*  uint8_t  bConfigurationValue; */
    0x00,       /*  uint8_t  iConfiguration; */
    0x40,       /*  uint8_t  bmAttributes;
                 Bit 7: Bus-powered,
                     6: Self-powered,
                     5 Remote-wakwup,
                     4..0: resvd */
    0x00,       /*  uint8_t  MaxPower; */

    /* USB 1.1:
     * USB 2.0, single TT organization (mandatory):
     *    one interface, protocol 0
     *
     * USB 2.0, multiple TT organization (optional):
     *    two interfaces, protocols 1 (like single TT)
     *    and 2 (multiple TT mode) ... config is
     *    sometimes settable
     *    NOT IMPLEMENTED
     */

    /* one interface */
    0x09, /*  uint8_t  if_bLength; */
    0x04, /*  uint8_t  if_bDescriptorType; Interface */
    0x00, /*  uint8_t  if_bInterfaceNumber; */
    0x00, /*  uint8_t  if_bAlternateSetting; */
    0x01, /*  uint8_t  if_bNumEndpoints; */
    0x09, /*  uint8_t  if_bInterfaceClass; HUB_CLASSCODE */
    0x00, /*  uint8_t  if_bInterfaceSubClass; */
    0x00, /*  uint8_t  if_bInterfaceProtocol; [usb1.1 or single tt] */
    0x00, /*  uint8_t  if_iInterface; */

    /* one endpoint (status change endpoint) */
    0x07,       /*  uint8_t  ep_bLength; */
    0x05,       /*  uint8_t  ep_bDescriptorType; Endpoint */
    0x81,       /*  uint8_t  ep_bEndpointAddress; IN Endpoint 1 */
    0x03,       /*  uint8_t  ep_bmAttributes; Interrupt */
    0x02, 0x00, /*  uint16_t ep_wMaxPacketSize; 1 + (MAX_ROOT_PORTS / 8) */
    0xff        /*  uint8_t  ep_bInterval; (255ms -- usb 2.0 spec) */
};

/* Root hub control transfers execute synchronously */
static int rh_call_control(struct urb* urb) {
    struct usb_ctrlrequest* cmd = (struct usb_ctrlrequest*)urb->setup_packet;
    uint16_t                typeReq, wValue, wIndex, wLength;
    const uint8_t*          bufp = 0;
    uint8_t*                ubuf = urb->transfer_buffer;
    int                     len  = 0;

    typeReq                      = (cmd->bRequestType << 8) | cmd->bRequest;
    wValue                       = cmd->wValue;
    wIndex                       = cmd->wIndex;
    wLength                      = cmd->wLength;

    if (wLength > urb->transfer_buffer_length) {
        goto error;
    }

    /* set up for success */
    urb->status        = 0;
    urb->actual_length = wLength;
    switch (typeReq) {

        /* DEVICE REQUESTS */

    case DeviceOutRequest | USB_REQ_SET_CONFIGURATION:
        break;
    case DeviceRequest | USB_REQ_GET_DESCRIPTOR:
        switch (wValue & 0xff00) {
        case USB_DT_DEVICE << 8:
            bufp = usb11_rh_dev_descriptor;
            len  = 18;
            break;
        case USB_DT_CONFIG << 8:
            bufp = fs_rh_config_descriptor;
            len  = sizeof fs_rh_config_descriptor;
            break;
        default:
            goto error;
        }
        break;
    case DeviceOutRequest | USB_REQ_SET_ADDRESS:
        // wValue == urb->dev->devaddr
        usbprintk("root hub device address %d\n", wValue);
        break;

        /* CLASS REQUESTS (and errors) */

    default:
        /* non-generic request */
        urb->status = ohci_hub_control(typeReq, wValue, wIndex,
                                       ubuf, wLength);
        break;
    error:
        /* "protocol stall" on error */
        urb->status = -EPIPE;
        usbprintk("unsupported hub control message (maxchild %d)\n", urb->dev->maxchild);
    }
    if (urb->status) {
        urb->actual_length = 0;
        usbprintk("CTRL: TypeReq=0x%x val=0x%x idx=0x%x len=%d ==> %d\n", typeReq, wValue, wIndex, wLength, urb->status);
    }
    if (bufp) {
        if (urb->transfer_buffer_length < len) {
            len = urb->transfer_buffer_length;
        }
        urb->actual_length = len;
        // always USB_DIR_IN, toward host
        memcpy(ubuf, bufp, len);
    }

    /* any errors get returned through the urb completion */
    usb_hcd_giveback_urb(urb);
    return 0;
}


/*
 * There is no interrupt for the root hub, so usb_poll() looks at it instead.
 */

static int rh_status_urb(struct urb* urb) {
    int len = 1 + (urb->dev->maxchild / 8);

    if (usb_hcd.rh_urb || urb->status != -EINPROGRESS || urb->transfer_buffer_length < len) {
        usbprintk("not queuing rh status urb, stat %d\n", urb->status);
        return -EINVAL;
    }

    usb_hcd.rh_urb = urb;
    urb->hcpriv    = &usb_hcd; /* nonzero to indicate it's queued */
    return 0;
}

static void rh_report_status(void) {
    struct urb* urb = usb_hcd.rh_urb;
    int         length;

    /* do nothing if the hc is gone or the urb's been unlinked */
    if (!urb || urb->status != -EINPROGRESS || !usb_hcd_is_running()) {
        return;
    }

    length = ohci_hub_status_data(urb->transfer_buffer);
    if (length > 0) {
        usb_hcd.rh_urb     = NULL;
        urb->actual_length = length;
        urb->status        = 0;
        urb->hcpriv        = 0;
        usb_hcd_giveback_urb(urb);
    }
}


static int rh_urb_enqueue(struct urb* urb) {
    if (usb_pipeint(urb->pipe)) {
        return rh_status_urb(urb);
    }
    if (usb_pipecontrol(urb->pipe)) {
        return rh_call_control(urb);
    }
    return -EINVAL;
}

static void rh_status_dequeue(struct urb* urb) {
    /* note:  always a synchronous unlink */
    usb_hcd.rh_urb = NULL;
    urb->hcpriv    = 0;
    usb_hcd_giveback_urb(urb);
}


/**
 * usb_calc_bus_time - approximate periodic transaction time in nanoseconds
 * @speed: from dev->speed; USB_SPEED_{LOW,FULL}
 * @is_input: true iff the transaction sends data to the host
 * @bytecount: how many bytes in the transaction.
 *
 * Returns approximate bus time in nanoseconds for a periodic transaction.
 * See USB 2.0 spec section 5.11.3; only periodic transfers need to be
 * scheduled in software, this function is only used for such scheduling.
 */
int32_t usb_calc_bus_time(int speed, int is_input, int bytecount) {
    uint32_t tmp;

    switch (speed) {
    case USB_SPEED_LOW: /* INTR only */
        if (is_input) {
            tmp = (67667L * (31L + 10L * BitTime(bytecount))) / 1000L;
            return (64060L + (2 * BW_HUB_LS_SETUP) + BW_HOST_DELAY + tmp);
        } else {
            tmp = (66700L * (31L + 10L * BitTime(bytecount))) / 1000L;
            return (64107L + (2 * BW_HUB_LS_SETUP) + BW_HOST_DELAY + tmp);
        }
    case USB_SPEED_FULL: /* INTR only */
        tmp = (8354L * (31L + 10L * BitTime(bytecount))) / 1000L;
        return (9107L + BW_HOST_DELAY + tmp);
    default:
        dbg("bogus device speed!");
        return -1;
    }
}

/*
 * Generic HC operations.
 */


static void urb_unlink(struct urb* urb) {
    struct usb_device* dev;

    /* clear all state linking urb to this dev */

    list_del_init(&urb->urb_list);
    dev = urb->dev;
    usb_put_dev(dev);
}


/* may be called in any context with a valid urb->dev usecount
 * caller surrenders "ownership" of urb
 * expects usb_submit_urb() to have sanity checked and conditioned all
 * inputs in the urb
 */
int usb_hcd_submit_urb(struct urb* urb) {
    int status;

    if (usb_hcd.state != USB_HCD_RUNNING) {
        return -ESHUTDOWN;
    }

    /* urb->status changes on i/o completion (normal or fault) or unlinking. */
    usb_get_dev(urb->dev);
    list_add_tail(&urb->urb_list, &urb->dev->urb_list);

    /* increment urb's reference count as part of giving it to the
     * controller's code (which now controls it).  That guarantees that it either returns
     * an error or calls giveback(), but not both.
     */

    urb = usb_get_urb(urb);
    if (urb->dev == usb_hcd.root_hub) {
        /* It isn't real, its answers are written by the CPU to
         * urb->transfer_buffer.
         */
        status = rh_urb_enqueue(urb);
    } else {
        if (usb_pipecontrol(urb->pipe)) {
            urb->setup_dma = dma_address(urb->setup_packet);
        }
        if (urb->transfer_buffer_length != 0) {
            urb->transfer_dma = dma_address(urb->transfer_buffer);
        }
        status = ohci_urb_enqueue(urb);
    }

    if (status) {
        usb_put_urb(urb);
        urb_unlink(urb);
    }
    return status;
}


/* this makes the hcd giveback() the urb more quickly, by kicking it
 * off hardware queues (which may take a while) and returning it as
 * soon as practical.  we've already set up the urb's return status,
 * but we can't know if the callback completed already.
 */
static void unlink1(struct urb* urb) {
    if (urb == usb_hcd.rh_urb) {
        rh_status_dequeue(urb);
    } else {
        ohci_urb_dequeue(urb);
    }
}

struct completion_splice { // modified urb context:
    /* did we complete? */
    int            done;

    /* original urb data */
    usb_complete_t complete;
    void*          context;
};

static void unlink_complete(struct urb* urb) {
    struct completion_splice* splice;

    splice        = (struct completion_splice*)urb->context;

    /* issue original completion call */
    urb->complete = splice->complete;
    urb->context  = splice->context;
    urb->complete(urb);

    /* then let the synchronous unlink call complete */
    splice->done = 1;
}

/**
 * usb_unlink_urb - abort/cancel a transfer request for an endpoint
 * @urb: pointer to urb describing a previously submitted request
 *
 * This routine cancels an in-progress request.  The requests's
 * completion handler will be called with a status code indicating
 * that the request has been canceled, and that control of the URB
 * has been returned to that device driver.
 *
 * This waits, so completion functions may not call it.  Success is indicated by
 * returning zero, at which time the urb will have been unlinked, and the
 * completion function will have seen status -ENOENT.  Failure is indicated by
 * any other return value.
 *
 * The urb can't be used for something else until both this and its completion
 * function return.
 */
int usb_unlink_urb(struct urb* urb) {
    struct completion_splice splice;

    if (!urb || !urb->dev) {
        return -ENODEV;
    }

    /* It isn't queued, but usb_restart_stalled() could be about to do that */
    if (!urb->hcpriv) {
        list_del_init(&urb->urb_list);
        return -EINVAL;
    }

    /* Any status except -EINPROGRESS means something already started to
     * unlink this URB from the hardware.  So there's no more work to do.
     */
    if (urb->status != -EINPROGRESS) {
        return -EBUSY;
    }

    /* wait until the urb's completion fires.  the controller is
     * always async; an intercepted completion tells when it's done.
     */
    splice.done     = 0;
    splice.complete = urb->complete;
    splice.context  = urb->context;
    urb->complete   = unlink_complete;
    urb->context    = &splice;
    urb->status     = -ENOENT;
    unlink1(urb);

    /* wait till giveback, it takes a frame or two */
    usb_hcd_wait(USB_HCD_UNLINK_TIMEOUT, &splice.done);
    if (!splice.done) {
        /* The controller hangs. Get the urb back, it refers to splice. */
        ohci_disable();
        usb_poll();
    }
    return 0;
}

/* disables the endpoint: cancels any pending urbs, then synchronizes with
 * the hcd to make sure all endpoint state is gone from hardware. use for
 * set_configuration, set_interface, driver removal, physical disconnect.
 *
 * example:  an ed stored in usb_device.ep[], holding state related to endpoint
 * type, maxpacket size, toggle, halt status, and scheduling.
 */
void usb_hcd_endpoint_disable(struct usb_device* udev, int endpoint) {
    struct urb* urb;
    uint32_t    epnum = endpoint & USB_ENDPOINT_NUMBER_MASK;

rescan:
    /* (re)block new requests, as best we can */
    if (endpoint & USB_DIR_IN) {
        usb_endpoint_halt(udev, epnum, 0);
        udev->epmaxpacketin[epnum] = 0;
    } else {
        usb_endpoint_halt(udev, epnum, 1);
        udev->epmaxpacketout[epnum] = 0;
    }

    /* then kill any current requests */
    list_for_each_entry(urb, &udev->urb_list, urb_list) {
        int tmp = urb->pipe;

        /* ignore urbs for other endpoints */
        if (usb_pipeendpoint(tmp) != epnum) {
            continue;
        }
        if ((tmp ^ endpoint) & USB_DIR_IN) {
            continue;
        }

        if (urb->status != -EINPROGRESS) {
            continue;
        }
        usb_get_urb(urb);

        tmp = urb->status;
        if (tmp == -EINPROGRESS) {
            urb->status = -ESHUTDOWN;
        }

        /* kick hcd unless it's already returning this */
        if (tmp == -EINPROGRESS) {
            tmp = urb->pipe;
            unlink1(urb);
            usbprintk("shutdown urb %p pipe %08x ep%d%s\n", urb, tmp, usb_pipeendpoint(tmp),
                      (tmp & USB_DIR_IN) ? "in" : "out");
        }
        usb_put_urb(urb);

        /* list contents may have changed */
        goto rescan;
    }

    /* synchronize with the hardware, so old configuration state
     * clears out immediately (and will be freed).
     */
    ohci_endpoint_disable(udev, endpoint);
}

/**
 * usb_hcd_giveback_urb - return URB to device driver
 * @urb: urb being returned to the USB device driver.
 *
 * This hands the URB to its USB device driver, using its
 * completion function.  The controller's code has freed all per-urb resources
 * (and is done using urb->hcpriv).  The device driver won't cause problems
 * if it frees, modifies, or resubmits this URB.
 */
void usb_hcd_giveback_urb(struct urb* urb) {
    urb_unlink(urb);

    /* pass ownership to the completion handler */
    urb->complete(urb);
    usb_put_urb(urb);
}


/* The next transfer that nobody finished yet */
static struct urb* next_pending_urb(void) {
    struct usb_device* dev;
    struct urb*        urb;

    list_for_each_entry(dev, &usb_hcd.dev_list, dev_list) {
        list_for_each_entry(urb, &dev->urb_list, urb_list) {
            if (urb->status == -EINPROGRESS) {
                return urb;
            }
        }
    }
    return NULL;
}

/* The controller died while operations may still have been pending */
static void usb_hc_died(void) {
    struct urb* urb;

    usb_hcd.state = USB_HCD_STOPPED;

    /* The controller won't finish these anymore. Give them back, someone may
     * be waiting. That can change the lists, so always start from the beginning.
     */
    ohci_finish_unlinks();
    while ((urb = next_pending_urb()) != NULL) {
        usbprintk("shutdown urb %p pipe %x\n", urb, urb->pipe);
        urb->status = -ESHUTDOWN;
        unlink1(urb);
    }

    ohci_stop();
}


/**
 * usb_poll - handles everything the controller has done since the last time
 *
 * Calls the completion functions of the finished transfers. It never waits.
 */
void usb_poll(void) {
    if (usb_hcd.state == USB_HCD_STOPPED) {
        return;
    }

    rh_report_status();
    if (usb_hcd.state != USB_HCD_DEAD) {
        ohci_irq();
    }
    if (usb_hcd.state == USB_HCD_DEAD) {
        usb_hc_died();
    }
}

/* Timeouts and delays don't get closer by more than this at once, in
 * milliseconds. When the main loop was busy for longer than that, a transfer
 * wouldn't have had its chance. */
#define MAX_PAUSE 50

static void wait_for(int ms, const int* done, bool can_cancel) {
    int waited = 0;

    for (;;) {
        int passed;

        usb_poll();
        if ((done && *done) || waited >= ms) {
            return;
        }
        if (can_cancel && usb_hcd.state != USB_HCD_RUNNING) {
            return;
        }

        /* Most transfers only take a frame or two */
        passed = usb_pause(done ? waited >= 3 : ms - waited > 3);
        waited += passed < MAX_PAUSE ? passed : MAX_PAUSE;
    }
}

/**
 * usb_wait - keeps the USB going for some time
 * @ms: for how long
 * @done: stops earlier once this isn't 0. NULL to always wait for that long.
 *
 * It also stops earlier when the USB is about to be stopped, or failed.
 *
 * Use this for every delay in the USB code, except when starting and stopping
 * the controller. The main loop goes on in the meantime, see usb_pause().
 */
void usb_wait(int ms, const int* done) {
    wait_for(ms, done, true);
}

/* Same for what can't be left unfinished: the controller still uses memory
 * that is going to be released. */
void usb_hcd_wait(int ms, const int* done) {
    wait_for(ms, done, false);
}

/**
 * usb_hcd_start - starts the controller, and finds what's connected to it
 */
int usb_hcd_start(void) {
    int retval;

    memset(&usb_hcd, 0, sizeof(usb_hcd));
    usb_hcd.is_started  = 1;
    usb_hcd.devnum_next = 1;
    INIT_LIST_HEAD(&usb_hcd.dev_list);

    retval = ohci_start();
    if (retval < 0) {
        usb_hcd_stop();
    }
    return retval;
}

/* No new transfers from now on, and usb_wait() doesn't wait anymore */
void usb_hcd_cancel(void) {
    if (usb_hcd_is_running()) {
        usb_hcd.state = USB_HCD_STOPPING;
    }
}

/**
 * usb_hcd_stop - disconnects everything and stops the controller
 */
void usb_hcd_stop(void) {
    struct usb_device* hub;

    if (!usb_hcd.is_started) {
        return;
    }
    usbprintk("remove, state %x\n", usb_hcd.state);

    /* A dead controller was already stopped, its interrupts must stay ignored */
    usb_hcd_cancel();

    hub = usb_hcd.root_hub;
    usb_disconnect(&hub);
    usb_hcd.root_hub = NULL;

    ohci_stop();
    usb_hcd.state      = USB_HCD_STOPPED;
    usb_hcd.is_started = 0;
}
