#include "hcd.h"
#include "linux/usb.h"
#include "string.h"

/**
 * usb_init_urb - initializes a urb so that it can be used by a USB driver
 * @urb: pointer to the urb to initialize
 *
 * Initializes a urb so that the USB subsystem can use it properly.
 *
 * If a urb is created with a call to usb_alloc_urb() it is not
 * necessary to call this function.  Only use this if you allocate the
 * space for a struct urb on your own.  If you call this function, be
 * careful when freeing the memory for your urb that it is no longer in
 * use by the USB core.
 *
 * Only use this function if you _really_ understand what you are doing.
 */
void usb_init_urb(struct urb *urb) {
    if (urb) {
        memset(urb, 0, sizeof(*urb));
        urb->count = 1;
    }
}

/**
 * usb_alloc_urb - creates a new urb for a USB driver to use
 *
 * Creates an urb for the USB driver to use, initializes a few internal
 * structures, incrementes the usage counter, and returns a pointer to it.
 *
 * If no memory is available, NULL is returned.
 *
 * The driver must call usb_free_urb() when it is finished with the urb.
 */
struct urb *usb_alloc_urb(void) {
    struct urb *urb;

    urb = (struct urb *)malloc(sizeof(struct urb));
    if (!urb) {
        err("alloc_urb: malloc failed");
        return NULL;
    }
    usb_init_urb(urb);
    return urb;
}

/**
 * usb_free_urb - frees the memory used by a urb when all users of it are finished
 * @urb: pointer to the urb to free
 *
 * Must be called when a user of a urb is finished with it.  When the last user
 * of the urb calls this function, the memory of the urb is freed.
 *
 * Note: The transfer buffer associated with the urb is not freed, that must be
 * done elsewhere.
 */
void usb_free_urb(struct urb *urb) {
    if (urb)
        if (--urb->count == 0) {
            free(urb);
        }
}

/**
 * usb_get_urb - increments the reference count of the urb
 * @urb: pointer to the urb to modify
 *
 * This must be  called whenever a urb is transferred from a device driver to a
 * host controller driver.  This allows proper reference counting to happen
 * for urbs.
 *
 * A pointer to the urb with the incremented reference counter is returned.
 */
struct urb *usb_get_urb(struct urb *urb) {
    if (urb) {
        urb->count++;
        return urb;
    } else
        return NULL;
}


/*-------------------------------------------------------------------*/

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
 * the particular kind of transfer, although they will not initialize
 * any transfer flags.
 *
 * Successful submissions return 0; otherwise this routine returns a
 * negative error number.  If the submission is successful, the complete()
 * callback from the urb will be called exactly once, when the USB core and
 * host controller driver are finished with the urb.  When the completion
 * function is called, control of the URB is returned to the device
 * driver which issued the request.  The completion handler may then
 * immediately free or reuse that URB.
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
int usb_submit_urb(struct urb *urb) {
    int                    pipe, temp, max;
    struct usb_device     *dev;
    struct usb_operations *op;
    int                    is_out;
    if (!urb || urb->hcpriv || !urb->complete)
        return -EINVAL;
    if (!(dev = urb->dev) ||
        (dev->state < USB_STATE_DEFAULT) ||
        (!dev->bus) || (dev->devnum <= 0))
        return -ENODEV;
    if (!(op = dev->bus->op) || !op->submit_urb)
        return -ENODEV;

    urb->status        = -EINPROGRESS;
    urb->actual_length = 0;

    /* Lots of sanity checks, so HCDs can rely on clean data
     * and don't need to duplicate tests
     */
    pipe               = urb->pipe;
    temp               = usb_pipetype(pipe);
    is_out             = usb_pipeout(pipe);

    if (!usb_pipecontrol(pipe) && dev->state < USB_STATE_CONFIGURED)
        return -ENODEV;

    /* (actually HCDs may need to duplicate this, endpoint might yet
     * stall due to queued bulk/intr transactions that complete after
     * we check)
     */
    if (usb_endpoint_halted(dev, usb_pipeendpoint(pipe), is_out))
        return -EPIPE;

    max = usb_maxpacket(dev, pipe, is_out);
    if (max <= 0) {
        dbg("%s: bogus endpoint %d-%s on usb-%s-%s (bad maxpacket %d)",
            __FUNCTION__,
            usb_pipeendpoint(pipe), is_out ? "OUT" : "IN",
            dev->bus->bus_name, dev->devpath,
            max);
        return -EMSGSIZE;
    }

    /* isochronous transfers aren't supported */
    if (temp == PIPE_ISOCHRONOUS)
        return -EINVAL;

    /* the I/O buffer must be mapped/unmapped, except when length=0 */
    if (urb->transfer_buffer_length < 0)
        return -EMSGSIZE;

    /*
     * Force periodic transfer intervals to be legal values that are
     * a power of two (so HCDs don't need to).
     */
    if (temp == PIPE_INTERRUPT) {
        if (urb->interval <= 0 || urb->interval > 255)
            return -EINVAL;
        // NOTE ohci only handles up to 32
        temp = 128;
        /* power of two? */
        while (temp > urb->interval)
            temp >>= 1;
        urb->interval = temp;
    }

    return op->submit_urb(urb);
}

/*-------------------------------------------------------------------*/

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
 */
int usb_unlink_urb(struct urb *urb) {
    if (urb && urb->dev && urb->dev->bus && urb->dev->bus->op)
        return urb->dev->bus->op->unlink_urb(urb);
    else
        return -ENODEV;
}
