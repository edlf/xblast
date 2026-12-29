// SPDX-License-Identifier: GPL-2.0-only

#include "hcd.h"
#include "string.h"
#include "usb.h"
#include <stdlib.h>

/* How often to try to clear the same stall */
#define MAX_CLEAR_TRIES 3

/* Waiting for usb_restart_stalled(), linked by their urb_list */
static LIST_HEAD(stalled_urbs);

/* An empty urb, NULL if there isn't enough memory. To be released with usb_free_urb(). */
struct urb* usb_alloc_urb(void) {
    struct urb* urb = calloc(1, sizeof(*urb));

    if (urb) {
        INIT_LIST_HEAD(&urb->urb_list);
    }
    return urb;
}

/* Only when it isn't pending anymore: after its completion function returned, or after usb_unlink_urb().
 * Its transfer buffer isn't released. NULL is allowed. */
void usb_free_urb(struct urb* urb) {
    free(urb);
}

/**
 * usb_submit_urb - issue an asynchronous transfer request for an endpoint
 * @urb: pointer to the urb describing the request
 *
 * This submits a transfer request, and transfers control of the URB
 * describing that request to the USB subsystem.  Request completion will
 * be indicated later, asynchronously, by calling the completion handler.
 * The three types of completion are success, error, and unlink
 * (also called "request cancellation").
 * Completion functions may submit URBs.
 *
 * The caller must have correctly initialized the URB before submitting
 * it.  Functions such as usb_fill_bulk_urb() and usb_fill_control_urb() are
 * available to ensure that most fields are correctly initialized, for
 * the particular kind of transfer.
 *
 * Successful submissions return 0; otherwise this routine returns a
 * negative error number.  If the submission is successful, the complete()
 * callback from the urb will be called exactly once, when the USB core and
 * host controller driver are finished with the urb.  When the completion
 * function is called, control of the URB is returned to the device
 * driver which issued the request.  The completion handler may then
 * immediately reuse that URB.
 *
 * For control endpoints, the synchronous usb_control_msg() call is
 * often used instead of this call.
 * That is often used through convenience wrappers, for the requests
 * that are standardized in the USB 2.0 specification.  For bulk
 * endpoints, a synchronous usb_bulk_msg() call is available.
 *
 * Request Queuing:
 *
 * URBs may be submitted to endpoints before previous ones complete, to
 * minimize the impact of interrupt latencies and system overhead on data
 * throughput.  This may be required for some kinds of interrupt transfers. Such
 * queueing also maximizes bandwidth utilization by letting USB controllers
 * start work on later requests before driver software has finished the
 * completion processing for earlier requests.
 *
 * Reserved Bandwidth Transfers:
 *
 * Periodic transfers (interrupt) are performed repeatedly,
 * using the interval specified in the urb.  Submitting the first urb to
 * the endpoint reserves the bandwidth necessary to make those transfers.
 * If the USB subsystem can't allocate sufficient bandwidth to perform
 * the periodic request, submitting such a periodic request should fail.
 *
 * Device drivers must explicitly request that repetition, by ensuring that
 * some URB is always on the endpoint's queue (except possibly for short
 * periods during completion callacks).  When there is no longer an urb
 * queued, the endpoint's bandwidth reservation is canceled.  This means
 * drivers can use their completion handlers to ensure they keep bandwidth
 * they need, by reinitializing and resubmitting the just-completed urb
 * until the driver longer needs that periodic bandwidth.
 */
int usb_submit_urb(struct urb* urb) {
    struct usb_device* dev;
    int                type, endpoint, is_out;

    if (!urb || urb->hcpriv || !urb->complete) {
        return -EINVAL;
    }
    dev = urb->dev;
    if (!dev || dev->state < USB_STATE_DEFAULT || dev->devnum <= 0) {
        return -ENODEV;
    }

    urb->status        = -EINPROGRESS;
    urb->actual_length = 0;

    /* ohci_urb_enqueue() relies on all of this */
    type               = usb_pipetype(urb->pipe);
    endpoint           = usb_pipeendpoint(urb->pipe);
    is_out             = usb_pipeout(urb->pipe);

    if (type != PIPE_CONTROL && dev->state < USB_STATE_CONFIGURED) {
        return -ENODEV;
    }
    if (usb_endpoint_is_halted(dev, endpoint, is_out)) {
        return -EPIPE;
    }
    if (usb_maxpacket(dev, urb->pipe, is_out) <= 0) {
        usbprintk("endpoint %d-%s of %s can't be used\n", endpoint, is_out ? "OUT" : "IN", dev->devpath);
        return -EMSGSIZE;
    }
    if (type == PIPE_ISOCHRONOUS) {
        return -EINVAL; /* Not supported */
    }
    if (urb->transfer_buffer_length < 0) {
        return -EMSGSIZE;
    }

    if (type == PIPE_INTERRUPT) {
        int interval = 128;

        if (urb->interval <= 0 || urb->interval > 255) {
            return -EINVAL;
        }
        /* The controller needs a power of two. ed_get() limits it to 32. */
        while (interval > urb->interval) {
            interval /= 2;
        }
        urb->interval = interval;
    }

    return usb_hcd_submit_urb(urb);
}

/**
 * usb_submit_int_urb - usb_submit_urb() for a transfer that has to go on
 * @urb: pointer to the urb describing the request
 *
 * For completion functions that submit their interrupt urb again. An endpoint
 * that stalled doesn't do anything until that is cleared, which completion
 * functions can't do because it waits. The main loop does it instead, and
 * submits the urb afterwards. That also counts as successful here.
 *
 * If it can't be cleared, the urb completes with -ESHUTDOWN like when the
 * device is going away.
 */
int usb_submit_int_urb(struct urb* urb) {
    int status = usb_submit_urb(urb);

    if (status == -EPIPE) {
        list_add_tail(&urb->urb_list, &stalled_urbs);
        status = 0;
    }
    return status;
}

/* Clears the endpoints that stalled and submits their urbs again. To be called
 * regularly by the main loop, this waits. */
void usb_restart_stalled(void) {
    struct list_head* pos;
    int               count = 0;

    /* Only the ones there are now. An endpoint could stall again right away. */
    for (pos = stalled_urbs.next; pos != &stalled_urbs; pos = pos->next) {
        count++;
    }

    while (count-- > 0) {
        struct urb* urb = list_entry(stalled_urbs.next, struct urb, urb_list);
        int         status;

        list_del_init(&urb->urb_list);
        status = usb_clear_halt(urb->dev, urb->pipe);
        if (status == 0) {
            urb->clear_failures = 0;
            status              = usb_submit_urb(urb);
        } else if (++urb->clear_failures < MAX_CLEAR_TRIES) {
            list_add_tail(&urb->urb_list, &stalled_urbs);
            continue;
        }

        if (status != 0) {
            usbprintk("can't restart stalled endpoint --> %d\n", status);
            urb->status = -ESHUTDOWN;
            urb->complete(urb);
        }
    }
}
