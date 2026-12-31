// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * (C) Copyright Linus Torvalds 1999
 * (C) Copyright Johannes Erdfelt 1999-2001
 * (C) Copyright Andreas Gal 1999
 * (C) Copyright Gregory P. Smith 1999
 * (C) Copyright Deti Fliegl 1999
 * (C) Copyright Randy Dunlap 2000
 * (C) Copyright David Brownell 2000-2002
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
 * Root hub. It isn't a real device, its answers come from here and from ohci-hub.c.
 */

static const uint8_t rh_device_descriptor[] = {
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

static const uint8_t rh_config_descriptor[] = {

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

    /* one interface */
    0x09, /*  uint8_t  if_bLength; */
    0x04, /*  uint8_t  if_bDescriptorType; Interface */
    0x00, /*  uint8_t  if_bInterfaceNumber; */
    0x00, /*  uint8_t  if_bAlternateSetting; */
    0x01, /*  uint8_t  if_bNumEndpoints; */
    0x09, /*  uint8_t  if_bInterfaceClass; HUB_CLASSCODE */
    0x00, /*  uint8_t  if_bInterfaceSubClass; */
    0x00, /*  uint8_t  if_bInterfaceProtocol; */
    0x00, /*  uint8_t  if_iInterface; */

    /* one endpoint (status change endpoint) */
    0x07,       /*  uint8_t  ep_bLength; */
    0x05,       /*  uint8_t  ep_bDescriptorType; Endpoint */
    0x81,       /*  uint8_t  ep_bEndpointAddress; IN Endpoint 1 */
    0x03,       /*  uint8_t  ep_bmAttributes; Interrupt */
    0x02, 0x00, /*  uint16_t ep_wMaxPacketSize; 1 + (MAX_ROOT_PORTS / 8) */
    0xff        /*  uint8_t  ep_bInterval; (255ms -- usb 2.0 spec) */
};

/* Copies as much as was asked for */
static void rh_answer(struct urb* urb, const uint8_t* answer, int length) {
    if (length > urb->transfer_buffer_length) {
        length = urb->transfer_buffer_length;
    }
    memcpy(urb->transfer_buffer, answer, length);
    urb->actual_length = length;
}

/* Control transfers to the root hub are finished right away */
static void rh_call_control(struct urb* urb) {
    const struct usb_ctrlrequest* setup   = urb->setup_packet;
    const uint16_t                request = setup->bRequestType << 8 | setup->bRequest;

    urb->status                           = 0;
    urb->actual_length                    = setup->wLength;
    switch (request) {
    case DeviceOutRequest | USB_REQ_SET_CONFIGURATION:
    case DeviceOutRequest | USB_REQ_SET_ADDRESS:
        break;
    case DeviceRequest | USB_REQ_GET_DESCRIPTOR:
        if (setup->wValue >> 8 == USB_DT_DEVICE) {
            rh_answer(urb, rh_device_descriptor, sizeof(rh_device_descriptor));
        } else if (setup->wValue >> 8 == USB_DT_CONFIG) {
            rh_answer(urb, rh_config_descriptor, sizeof(rh_config_descriptor));
        } else {
            urb->status = -EPIPE;
        }
        break;
    default:
        urb->status = ohci_hub_control(request, setup->wValue, setup->wIndex, urb->transfer_buffer);
        break;
    }

    if (urb->status != 0) {
        urb->actual_length = 0;
        usbprintk("request 0x%x value 0x%x index 0x%x length %d --> %d\n", request, setup->wValue, setup->wIndex, setup->wLength, urb->status);
    }
    usb_hcd_giveback_urb(urb);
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
        rh_call_control(urb);
        return 0;
    }
    return -EINVAL;
}

static void rh_status_dequeue(struct urb* urb) {
    /* note:  always a synchronous unlink */
    usb_hcd.rh_urb = NULL;
    urb->hcpriv    = 0;
    usb_hcd_giveback_urb(urb);
}


/* In nanoseconds, from section 5.11.3 of the USB 2.0 spec */
#define FULL_SPEED_TIME       9107
#define LOW_SPEED_INPUT_TIME  64060
#define LOW_SPEED_OUTPUT_TIME 64107
#define HUB_LOW_SPEED_SETUP   333  /* 4 full-speed bit times (est.) */
#define HOST_DELAY            1000 /* Time the controller needs, there's no exact value */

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
    /* With the average number of stuffed bits, not with the worst case */
    const int bits         = 7 * 8 * bytecount / 6;
    const int tenths       = 31 + 10 * bits; /* of a bit, with 3.1 for the rest of the packet */
    const int hub_and_host = 2 * HUB_LOW_SPEED_SETUP + HOST_DELAY;

    if (speed == USB_SPEED_FULL) {
        return FULL_SPEED_TIME + HOST_DELAY + 8354 * tenths / 1000;
    }
    if (is_input) {
        return LOW_SPEED_INPUT_TIME + hub_and_host + 67667 * tenths / 1000;
    }
    return LOW_SPEED_OUTPUT_TIME + hub_and_host + 66700 * tenths / 1000;
}

/* Gives a transfer to the controller. Only for usb_submit_urb(), which checks
 * everything first. If it returns 0, the urb is pending until
 * usb_hcd_giveback_urb().
 */
int usb_hcd_submit_urb(struct urb* urb) {
    int status;

    if (usb_hcd.state != USB_HCD_RUNNING) {
        return -ESHUTDOWN;
    }

    list_add_tail(&urb->urb_list, &urb->dev->urb_list);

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
        list_del_init(&urb->urb_list);
    }
    return status;
}


/* Takes the urb back from the controller, which may take until the next frame.
 * Its status has to be set already.
 */
static void start_unlink(struct urb* urb) {
    if (urb == usb_hcd.rh_urb) {
        rh_status_dequeue(urb);
    } else {
        ohci_urb_dequeue(urb);
    }
}

/* What the urb has as its context while usb_unlink_urb() waits for it */
struct completion_splice {
    /* did we complete? */
    int            done;

    /* original urb data */
    usb_complete_t complete;
    void*          context;
};

static void unlink_complete(struct urb* urb) {
    struct completion_splice* splice = urb->context;

    /* issue original completion call */
    urb->complete                    = splice->complete;
    urb->context                     = splice->context;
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
    start_unlink(urb);

    /* wait till giveback, it takes a frame or two */
    usb_hcd_wait(USB_HCD_UNLINK_TIMEOUT, &splice.done);
    if (!splice.done) {
        /* The controller hangs. Get the urb back, it refers to splice. */
        ohci_disable();
        usb_poll();
    }
    return 0;
}

/* The next pending transfer of an endpoint */
static struct urb* find_pending_urb(const struct usb_device* dev, int endpoint, int is_out) {
    struct urb* urb;

    list_for_each_entry(urb, &dev->urb_list, urb_list) {
        if (usb_pipeendpoint(urb->pipe) == endpoint && usb_pipeout(urb->pipe) == is_out && urb->status == -EINPROGRESS) {
            return urb;
        }
    }
    return NULL;
}

/* Cancels the pending transfers of an endpoint, and waits until the controller
 * doesn't use it anymore. The endpoint is what's in bEndpointAddress.
 */
void usb_hcd_endpoint_disable(struct usb_device* dev, int endpoint) {
    const int   number = endpoint & USB_ENDPOINT_NUMBER_MASK;
    const int   is_out = usb_endpoint_out(endpoint);
    struct urb* urb;

    /* New transfers fail from now on */
    usb_endpoint_set_halted(dev, number, is_out);
    dev->max_packet[is_out][number] = 0;

    /* That can change the list, so always start from the beginning */
    while ((urb = find_pending_urb(dev, number, is_out)) != NULL) {
        usbprintk("shutdown urb %p pipe %08x\n", urb, urb->pipe);
        urb->status = -ESHUTDOWN;
        start_unlink(urb);
    }

    ohci_endpoint_disable(dev, endpoint);
}

/* The transfer is finished or was cancelled, the controller doesn't use it
 * anymore. Its completion function can submit it again.
 */
void usb_hcd_giveback_urb(struct urb* urb) {
    list_del_init(&urb->urb_list);
    urb->complete(urb);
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
        start_unlink(urb);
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
        ohci_handle_events();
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
    usb_hcd.is_started   = 1;
    usb_hcd.next_address = 1;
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
