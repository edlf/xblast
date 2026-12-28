// SPDX-License-Identifier: GPL-2.0-only

/*
 * message.c - synchronous message handling
 */
#include "string.h"
#include "usb.h"

#include "hcd.h"
#include <stdlib.h>

struct usb_api_data {
    int done;
};

static void usb_api_blocking_completion(struct urb* urb) {
    struct usb_api_data* awd = (struct usb_api_data*)urb->context;

    awd->done                = 1;
}

// Starts urb and waits for completion or timeout
static int usb_start_wait_urb(struct urb* urb, int timeout, int* actual_length) {
    struct usb_api_data awd;
    int                 status;

    awd.done     = 0;

    urb->context = &awd;
    status       = usb_submit_urb(urb);
    if (status) {
        // something went wrong
        usb_free_urb(urb);
        return status;
    }

    usb_wait(timeout, &awd.done);

    if (!awd.done) {
        if (urb->status != -EINPROGRESS) { /* No callback?!! */
            usbprintk("usb: raced timeout, pipe 0x%x status %d\n", urb->pipe, urb->status);
            status = urb->status;
        } else {
            usbprintk("usb_control/bulk_msg: timeout\n");
            usb_unlink_urb(urb); // remove urb safely
            status = -ETIMEDOUT;
        }
    } else {
        status = urb->status;
    }

    if (actual_length) {
        *actual_length = urb->actual_length;
    }

    usb_free_urb(urb);
    return status;
}

/*-------------------------------------------------------------------*/
// returns status (negative) or length (positive)
static int usb_internal_control_msg(struct usb_device* usb_dev, uint32_t pipe,
                                    struct usb_ctrlrequest* cmd, void* data, int len, int timeout) {
    struct urb* urb;
    int         retv;
    int         length;

    urb = usb_alloc_urb();
    if (!urb) {
        return -ENOMEM;
    }

    usb_fill_control_urb(urb, usb_dev, pipe, (uint8_t*)cmd, data, len,
                         usb_api_blocking_completion, 0);

    retv = usb_start_wait_urb(urb, timeout, &length);

    if (retv < 0) {
        return retv;
    } else {
        return length;
    }
}

/**
 *    usb_control_msg - Builds a control urb, sends it off and waits for completion
 *    @dev: pointer to the usb device to send the message to
 *    @pipe: endpoint "pipe" to send the message to
 *    @request: USB message request value
 *    @requesttype: USB message request type value
 *    @value: USB message value
 *    @index: USB message index value
 *    @data: pointer to the data to send
 *    @size: length in bytes of the data to send
 *    @timeout: time in milliseconds to wait for the message to complete before
 *        timing out
 *
 *    This function sends a simple control message to a specified endpoint
 *    and waits for the message to complete, or timeout.
 *
 *    If successful, it returns the number of bytes transferred, otherwise a negative error number.
 *
 *    This waits, so completion functions may not call it. They can use
 *    usb_submit_urb().
 */
int usb_control_msg(struct usb_device* dev, uint32_t pipe, uint8_t request, uint8_t requesttype,
                    uint16_t value, uint16_t index, void* data, uint16_t size, int timeout) {
    struct usb_ctrlrequest* dr = malloc(sizeof(struct usb_ctrlrequest));
    int                     ret;

    if (!dr) {
        return -ENOMEM;
    }

    dr->bRequestType = requesttype;
    dr->bRequest     = request;
    dr->wValue       = value;
    dr->wIndex       = index;
    dr->wLength      = size;

    ret              = usb_internal_control_msg(dev, pipe, dr, data, size, timeout);

    free(dr);

    return ret;
}


/**
 *    usb_bulk_msg - Builds a bulk urb, sends it off and waits for completion
 *    @usb_dev: pointer to the usb device to send the message to
 *    @pipe: endpoint "pipe" to send the message to
 *    @data: pointer to the data to send
 *    @len: length in bytes of the data to send
 *    @actual_length: pointer to a location to put the actual length transferred in bytes
 *    @timeout: time in milliseconds to wait for the message to complete before
 *        timing out
 *
 *    This function sends a simple bulk message to a specified endpoint
 *    and waits for the message to complete, or timeout.
 *
 *    If successful, it returns 0, otherwise a negative error number.
 *    The number of actual bytes transferred will be stored in the
 *    actual_length paramater.
 *
 *    This waits, so completion functions may not call it. They can use
 *    usb_submit_urb().
 */
int usb_bulk_msg(struct usb_device* usb_dev, uint32_t pipe,
                 void* data, int len, int* actual_length, int timeout) {
    struct urb* urb;

    if (len < 0) {
        return -EINVAL;
    }

    urb = usb_alloc_urb();
    if (!urb) {
        return -ENOMEM;
    }

    usb_fill_bulk_urb(urb, usb_dev, pipe, data, len,
                      usb_api_blocking_completion, 0);

    return usb_start_wait_urb(urb, timeout, actual_length);
}

/*-------------------------------------------------------------------*/

/**
 * usb_get_descriptor - issues a generic GET_DESCRIPTOR request
 * @dev: the device whose descriptor is being retrieved
 * @type: the descriptor type (USB_DT_*)
 * @index: the number of the descriptor
 * @buf: where to put the descriptor
 * @size: how big is "buf"?
 *
 * Gets a USB descriptor.  Convenience functions exist to simplify
 * getting some types of descriptors.  Use
 * usb_get_device_descriptor() for USB_DT_DEVICE,
 * and usb_string() for USB_DT_STRING.
 * Configuration descriptors (USB_DT_CONFIG) are part of the device
 * structure, at least for the current configuration.
 * In addition to a number of USB-standard descriptors, some
 * devices also use class-specific or vendor-specific descriptors.
 *
 * This waits, so completion functions may not call it.
 *
 * Returns the number of bytes received on success, or else the status code
 * returned by the underlying usb_control_msg() call.
 */
int usb_get_descriptor(struct usb_device* dev, uint8_t type, uint8_t index, void* buf, int size) {
    int i      = 5;
    int result = -1;

    memset(buf, 0, size); // Make sure we parse really received data

    while (i--) {
        /* retries if the returned length was 0; flakey device */
        if ((result = usb_control_msg(dev, usb_rcvctrlpipe(dev, 0),
                                      USB_REQ_GET_DESCRIPTOR, USB_DIR_IN,
                                      (type << 8) + index, 0, buf, size,
                                      USB_CTRL_GET_TIMEOUT)) > 0 ||
            result == -EPIPE) {
            break;
        }
    }
    return result;
}

/**
 * usb_get_string - gets a string descriptor
 * @dev: the device whose string descriptor is being retrieved
 * @langid: code for language chosen (from string descriptor zero)
 * @index: the number of the descriptor
 * @buf: where to put the string
 * @size: how big is "buf"?
 *
 * Retrieves a string, encoded using UTF-16LE (Unicode, 16 bits per character,
 * in little-endian byte order).
 * The usb_string() function will often be a convenient way to turn
 * these strings into printable form.
 *
 * Strings may be referenced in device, configuration, interface, or other
 * descriptors, and could also be used in vendor-specific ways.
 *
 * This waits, so completion functions may not call it.
 *
 * Returns the number of bytes received on success, or else the status code
 * returned by the underlying usb_control_msg() call.
 */
static int usb_get_string(struct usb_device* dev, uint16_t langid, uint8_t index, void* buf, int size) {
    return usb_control_msg(dev, usb_rcvctrlpipe(dev, 0),
                           USB_REQ_GET_DESCRIPTOR, USB_DIR_IN,
                           (USB_DT_STRING << 8) + index, langid, buf, size,
                           USB_CTRL_GET_TIMEOUT);
}

/**
 * usb_get_device_descriptor - (re)reads the device descriptor
 * @dev: the device whose device descriptor is being updated
 *
 * Updates the copy of the device descriptor stored in the device structure,
 * which dedicates space for this purpose.  Note that several fields are
 * converted to the host CPU's byte order:  the USB version (bcdUSB), and
 * vendors product and version fields (idVendor, idProduct, and bcdDevice).
 * That lets device drivers compare against non-byteswapped constants.
 *
 * There's normally no need to use this call, although some devices
 * will change their descriptors after events like updating firmware.
 *
 * This waits, so completion functions may not call it.
 *
 * Returns the number of bytes received on success, or else the status code
 * returned by the underlying usb_control_msg() call.
 */
int usb_get_device_descriptor(struct usb_device* dev) {
    return usb_get_descriptor(dev, USB_DT_DEVICE, 0, &dev->descriptor,
                              sizeof(dev->descriptor));
}

// used when setting up a config
static void usb_set_maxpacket(struct usb_device* dev) {
    int i, b;

    /* NOTE:  affects all endpoints _except_ ep0 */
    for (i = 0; i < dev->actconfig->desc.bNumInterfaces; i++) {
        struct usb_interface*      ifp = dev->actconfig->interface + i;
        struct usb_host_interface* as  = ifp->altsetting;
        struct usb_host_endpoint*  ep  = as->endpoint;
        int                        e;

        for (e = 0; e < as->desc.bNumEndpoints; e++) {
            struct usb_endpoint_descriptor* d;
            d = &ep[e].desc;
            b = d->bEndpointAddress & USB_ENDPOINT_NUMBER_MASK;
            if ((d->bmAttributes & USB_ENDPOINT_XFERTYPE_MASK) ==
                USB_ENDPOINT_XFER_CONTROL) { /* Control => bidirectional */
                dev->epmaxpacketout[b] = d->wMaxPacketSize;
                dev->epmaxpacketin[b]  = d->wMaxPacketSize;
            } else if (usb_endpoint_out(d->bEndpointAddress)) {
                if (d->wMaxPacketSize > dev->epmaxpacketout[b]) {
                    dev->epmaxpacketout[b] = d->wMaxPacketSize;
                }
            } else {
                if (d->wMaxPacketSize > dev->epmaxpacketin[b]) {
                    dev->epmaxpacketin[b] = d->wMaxPacketSize;
                }
            }
        }
    }
}

/**
 * usb_clear_halt - tells device to clear endpoint halt/stall condition
 * @dev: device whose endpoint is halted
 * @pipe: endpoint "pipe" being cleared
 *
 * This is used to clear halt conditions for bulk and interrupt endpoints,
 * as reported by URB completion status.  Endpoints that are halted are
 * sometimes referred to as being "stalled".  Such endpoints are unable
 * to transmit or receive data until the halt status is cleared.  Any URBs
 * queued for such an endpoint should normally be unlinked by the driver
 * before clearing the halt condition, as described in sections 5.7.5
 * and 5.8.5 of the USB 2.0 spec.
 *
 * Note that control and isochronous endpoints don't halt, although control
 * endpoints report "protocol stall" (for unsupported requests) using the
 * same status code used to report a true stall.
 *
 * This waits, so completion functions may not call it.
 *
 * Returns zero on success, or else the status code returned by the
 * underlying usb_control_msg() call.
 */
int usb_clear_halt(struct usb_device* dev, int pipe) {
    int result;
    int endp = usb_pipeendpoint(pipe);

    if (usb_pipein(pipe)) {
        endp |= USB_DIR_IN;
    }

    /* we don't care if it wasn't halted first. in fact some devices
     * (like some ibmcam model 1 units) seem to expect hosts to make
     * this request for iso endpoints, which can't halt!
     */
    result = usb_control_msg(dev, usb_sndctrlpipe(dev, 0),
                             USB_REQ_CLEAR_FEATURE, USB_RECIP_ENDPOINT, 0, endp, NULL, 0,
                             USB_CTRL_SET_TIMEOUT);

    /* don't un-halt or force to DATA0 except on success */
    if (result < 0) {
        return result;
    }

    /* NOTE:  seems like Microsoft and Apple don't bother verifying
     * the clear "took", so some devices could lock up if you check...
     * such as the Hagiwara FlashGate DUAL.  So we won't bother.
     */

    /* toggle was reset by the clear, then ep was reactivated */
    usb_settoggle(dev, usb_pipeendpoint(pipe), usb_pipeout(pipe), 0);
    usb_endpoint_running(dev, usb_pipeendpoint(pipe), usb_pipeout(pipe));

    return 0;
}

/**
 * usb_set_configuration - Makes a particular device setting be current
 * @dev: the device whose configuration is being updated
 * @configuration: the configuration being chosen.
 *
 * This is used to enable non-default device modes.  Not all devices
 * support this kind of configurability.  By default, configuration
 * zero is selected after enumeration; many devices only have a single
 * configuration.
 *
 * USB devices may support one or more configurations, which affect
 * power consumption and the functionality available.  For example,
 * the default configuration is limited to using 100mA of bus power,
 * so that when certain device functionality requires more power,
 * and the device is bus powered, that functionality will be in some
 * non-default device configuration.  Other device modes may also be
 * reflected as configuration options, such as whether two ISDN
 * channels are presented as independent 64Kb/s interfaces or as one
 * bonded 128Kb/s interface.
 *
 * This waits, so completion functions may not call it.
 *
 * Returns zero on success, or else the status code returned by the
 * underlying usb_control_msg() call.
 */
int usb_set_configuration(struct usb_device* dev, int configuration) {
    int                     i, ret;
    struct usb_host_config* cp = NULL;

    for (i = 0; i < dev->descriptor.bNumConfigurations; i++) {
        if (dev->config[i].desc.bConfigurationValue == configuration) {
            cp = &dev->config[i];
            break;
        }
    }
    if (!cp || configuration == 0) {
        usbprintk("selecting invalid configuration %d\n", configuration);
        return -EINVAL;
    }

    /* if it's already configured, clear out old state first. */
    if (dev->state != USB_STATE_ADDRESS) {
        for (i = 1 /* skip ep0 */; i < 16; i++) {
            usb_hcd_endpoint_disable(dev, i);
            usb_hcd_endpoint_disable(dev, USB_DIR_IN | i);
        }
    }
    dev->toggle[0] = dev->toggle[1] = 0;
    dev->halted[0] = dev->halted[1] = 0;
    dev->state                      = USB_STATE_ADDRESS;

    if ((ret = usb_control_msg(dev, usb_sndctrlpipe(dev, 0),
                               USB_REQ_SET_CONFIGURATION, 0, configuration, 0,
                               NULL, 0, USB_CTRL_SET_TIMEOUT)) < 0) {
        return ret;
    }
    dev->state     = USB_STATE_CONFIGURED;
    dev->actconfig = cp;

    /* reset more hc/hcd endpoint state */
    usb_set_maxpacket(dev);

    return 0;
}


/**
 * usb_string - returns ISO 8859-1 version of a string descriptor
 * @dev: the device whose string descriptor is being retrieved
 * @index: the number of the descriptor
 * @buf: where to put the string
 * @size: how big is "buf"?
 *
 * This converts the UTF-16LE encoded strings returned by devices, from
 * usb_get_string_descriptor(), to null-terminated ISO-8859-1 encoded ones
 * that are easier to use.  Note that all characters
 * in the chosen descriptor that can't be encoded using ISO-8859-1
 * are converted to the question mark ("?") character, and this function
 * chooses strings in the first language supported by the device.
 *
 * The ASCII (or, redundantly, "US-ASCII") character set is the seven-bit
 * subset of ISO 8859-1. ISO-8859-1 is the eight-bit subset of Unicode,
 * and is appropriate for use many uses of English and several other
 * Western European languages.  (But it doesn't include the "Euro" symbol.)
 *
 * This waits, so completion functions may not call it.
 *
 * Returns length of the string (>= 0) or usb_control_msg status (< 0).
 */
int usb_string(struct usb_device* dev, int index, char* buf, size_t size) {
    uint8_t* tbuf;
    int      err, len;
    uint32_t u, idx;

    if (size <= 0 || !buf || !index) {
        return -EINVAL;
    }
    buf[0] = 0;
    tbuf   = malloc(256);
    if (!tbuf) {
        return -ENOMEM;
    }

    /* get langid for strings if it's not yet known */
    if (!dev->have_langid) {
        err = usb_get_string(dev, 0, 0, tbuf, 4);
        if (err < 0) {
            err("error getting string descriptor 0 (error=%d)", err);
            goto errout;
        } else if (err < 4 || tbuf[0] < 4) {
            err("string descriptor 0 too short");
            err = -EINVAL;
            goto errout;
        } else {
            dev->have_langid   = -1;
            dev->string_langid = tbuf[2] | (tbuf[3] << 8);
            /* always use the first langid listed */
            dbg("USB device number %d default language ID 0x%x\n",
                dev->devnum, dev->string_langid);
        }
    }

    /*
     * ask for the length of the string
     */

    err = usb_get_string(dev, dev->string_langid, index, tbuf, 2);
    if (err < 2) {
        if (err >= 0) {
            err = -EINVAL;
        }
        goto errout;
    }
    len = tbuf[0];

    err = usb_get_string(dev, dev->string_langid, index, tbuf, len);
    if (err < 0) {
        goto errout;
    }

    size--; /* leave room for trailing NULL char in output buffer */
    for (idx = 0, u = 2; u + 1 < err; u += 2) {
        if (idx >= size) {
            break;
        }
        if (tbuf[u + 1]) {    /* high byte */
            buf[idx++] = '?'; /* non ISO-8859-1 character */
        } else {
            buf[idx++] = tbuf[u];
        }
    }
    buf[idx] = 0;
    err      = idx;

errout:
    free(tbuf);
    return err;
}
