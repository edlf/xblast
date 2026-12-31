// SPDX-License-Identifier: GPL-2.0-only

/*
 * message.c - synchronous message handling
 */
#include "string.h"
#include "usb.h"

#include "hcd.h"
#include <stdlib.h>

static void usb_blocking_complete(struct urb* urb) {
    *(int*)urb->context = 1;
}

/* Sends the urb, waits until it's done and frees it. actual_length is only set if it could be sent. */
static int usb_start_wait_urb(struct urb* urb, int timeout, int* actual_length) {
    int done = 0;
    int status;

    urb->context = &done;
    status       = usb_submit_urb(urb);
    if (status == 0) {
        usb_wait(timeout, &done);
        if (!done && urb->status == -EINPROGRESS) {
            usbprintk("timeout, pipe 0x%x\n", urb->pipe);
            usb_unlink_urb(urb);
            status = -ETIMEDOUT;
        } else {
            status = urb->status;
        }
        *actual_length = urb->actual_length;
    }

    usb_free_urb(urb);
    return status;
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
    struct usb_ctrlrequest* setup  = malloc(sizeof(struct usb_ctrlrequest));
    struct urb*             urb    = usb_alloc_urb();
    int                     length = 0;
    int                     status;

    if (!setup || !urb) {
        usb_free_urb(urb);
        free(setup);
        return -ENOMEM;
    }

    setup->bRequestType = requesttype;
    setup->bRequest     = request;
    setup->wValue       = value;
    setup->wIndex       = index;
    setup->wLength      = size;

    usb_fill_control_urb(urb, dev, pipe, setup, data, size, usb_blocking_complete, NULL);
    status = usb_start_wait_urb(urb, timeout, &length);
    free(setup);

    return status < 0 ? status : length;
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
 *    actual_length parameter. It isn't changed if nothing could be sent.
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
                      usb_blocking_complete, NULL);

    return usb_start_wait_urb(urb, timeout, actual_length);
}

/**
 * usb_get_descriptor - issues a generic GET_DESCRIPTOR request
 * @dev: the device whose descriptor is being retrieved
 * @type: the descriptor type (USB_DT_*)
 * @index: the number of the descriptor
 * @buf: where to put the descriptor
 * @size: how big is "buf"?
 *
 * Gets a USB descriptor. Use usb_string() for USB_DT_STRING. The ones of the
 * device and its configurations are already in the device structure.
 *
 * This waits, so completion functions may not call it.
 *
 * Returns the number of bytes received on success, or else the status code
 * returned by the underlying usb_control_msg() call.
 */
int usb_get_descriptor(struct usb_device* dev, uint8_t type, uint8_t index, void* buf, int size) {
    int result = -1;

    memset(buf, 0, size); // Make sure we parse really received data

    /* Some devices don't answer the first time, or with nothing. A stall means that it doesn't have it. */
    for (int tries = 0; tries < 5 && result <= 0 && result != -EPIPE; tries++) {
        result = usb_control_msg(dev, usb_rcvctrlpipe(dev, 0),
                                 USB_REQ_GET_DESCRIPTOR, USB_DIR_IN,
                                 (type << 8) + index, 0, buf, size,
                                 USB_CTRL_GET_TIMEOUT);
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

/* The most that a packet can have, except for sound which isn't used */
#define MAX_PACKET_LOW_SPEED  8
#define MAX_PACKET_FULL_SPEED 64

/* From the descriptors, for every endpoint except 0. Only the first setting of each interface is ever used. */
static void usb_set_maxpacket(struct usb_device* dev) {
    const int limit = dev->speed == USB_SPEED_LOW ? MAX_PACKET_LOW_SPEED : MAX_PACKET_FULL_SPEED;

    for (int i = 0; i < dev->actconfig->desc.bNumInterfaces; i++) {
        const struct usb_host_interface* setting = &dev->actconfig->interface[i].altsetting[0];

        for (int j = 0; j < setting->desc.bNumEndpoints; j++) {
            const struct usb_endpoint_descriptor* endpoint = &setting->endpoint[j];
            const int                             number   = endpoint->bEndpointAddress & USB_ENDPOINT_NUMBER_MASK;
            const int                             size     = endpoint->wMaxPacketSize < limit ? endpoint->wMaxPacketSize : limit;

            if ((endpoint->bmAttributes & USB_ENDPOINT_XFERTYPE_MASK) == USB_ENDPOINT_XFER_CONTROL) {
                /* These go both ways */
                dev->max_packet[0][number] = size;
                dev->max_packet[1][number] = size;
            } else {
                int* const max = &dev->max_packet[usb_endpoint_out(endpoint->bEndpointAddress)][number];

                if (size > *max) {
                    *max = size;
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
    const int      is_out = usb_pipeout(pipe);
    const uint32_t bit    = 1 << usb_pipeendpoint(pipe);
    int            result;

    result = usb_control_msg(dev, usb_sndctrlpipe(dev, 0),
                             USB_REQ_CLEAR_FEATURE, USB_RECIP_ENDPOINT, 0,
                             usb_pipeendpoint(pipe) | usb_pipein(pipe), NULL, 0,
                             USB_CTRL_SET_TIMEOUT);
    if (result < 0) {
        return result;
    }

    /* NOTE:  seems like Microsoft and Apple don't bother verifying
     * the clear "took", so some devices could lock up if you check...
     * such as the Hagiwara FlashGate DUAL.  So we won't bother.
     */

    /* The device starts with DATA0 again after this */
    dev->needs_toggle_reset[is_out] |= bit;
    dev->halted[is_out] &= ~bit;
    return 0;
}

/**
 * usb_set_configuration - Makes a particular device setting be current
 * @dev: the device whose configuration is being updated
 * @configuration: the configuration being chosen.
 *
 * The device only does what it's for after this. It can have more than one
 * configuration, they may not use the same amount of power for example.
 *
 * This waits, so completion functions may not call it.
 *
 * Returns zero on success, or else the status code returned by the
 * underlying usb_control_msg() call.
 */
int usb_set_configuration(struct usb_device* dev, int configuration) {
    struct usb_host_config* config = NULL;
    int                     result;

    for (int i = 0; i < dev->descriptor.bNumConfigurations; i++) {
        if (dev->config[i].desc.bConfigurationValue == configuration) {
            config = &dev->config[i];
            break;
        }
    }
    if (!config || configuration == 0) {
        usbprintk("selecting invalid configuration %d\n", configuration);
        return -EINVAL;
    }

    /* if it's already configured, clear out old state first. */
    if (dev->state != USB_STATE_ADDRESS) {
        for (int i = 1 /* skip ep0 */; i < 16; i++) {
            usb_hcd_endpoint_disable(dev, i);
            usb_hcd_endpoint_disable(dev, USB_DIR_IN | i);
        }
    }
    for (int is_out = 0; is_out <= 1; is_out++) {
        dev->needs_toggle_reset[is_out] = 0xffff;
        dev->halted[is_out]             = 0;
    }
    dev->state = USB_STATE_ADDRESS;

    result     = usb_control_msg(dev, usb_sndctrlpipe(dev, 0),
                                 USB_REQ_SET_CONFIGURATION, 0, configuration, 0,
                                 NULL, 0, USB_CTRL_SET_TIMEOUT);
    if (result < 0) {
        usbprintk("device %d refuses configuration %d (%d)\n", dev->devnum, configuration, result);
        return result;
    }

    dev->state     = USB_STATE_CONFIGURED;
    dev->actconfig = config;
    usb_set_maxpacket(dev);
    return 0;
}

#define MAX_STRING_DESCRIPTOR 256

/* Finds out which languages its strings have, and uses the first one. Returns 0 or a negative error number. */
static int read_language(struct usb_device* dev, uint8_t* buffer) {
    int length;

    if (dev->have_langid) {
        return 0;
    }

    length = usb_get_string(dev, 0, 0, buffer, 4);
    if (length < 0) {
        usbprintk("error getting string descriptor 0 (error=%d)\n", length);
        return length;
    }
    if (length < 4 || buffer[0] < 4) {
        usbprintk("string descriptor 0 too short\n");
        return -EINVAL;
    }

    dev->have_langid   = true;
    dev->string_langid = buffer[2] | buffer[3] << 8;
    return 0;
}

/* Returns its length or a negative error number */
static int read_string_descriptor(struct usb_device* dev, int index, uint8_t* buffer) {
    /* It starts with its length */
    const int length = usb_get_string(dev, dev->string_langid, index, buffer, 2);

    if (length < 2) {
        return length < 0 ? length : -EINVAL;
    }
    return usb_get_string(dev, dev->string_langid, index, buffer, buffer[0]);
}

/* From UTF-16LE, that starts after the length and type of the descriptor. Returns the length of the text. */
static int copy_string(char* text, int size, const uint8_t* descriptor, int descriptor_length) {
    int length = 0;

    for (int i = 2; i + 1 < descriptor_length && length < size - 1; i += 2) {
        text[length] = descriptor[i + 1] == 0 ? descriptor[i] : '?'; /* non ISO-8859-1 character */
        length++;
    }
    text[length] = 0;
    return length;
}

/**
 * usb_string - returns ISO 8859-1 version of a string descriptor
 * @dev: the device whose string descriptor is being retrieved
 * @index: the number of the descriptor
 * @buf: where to put the string
 * @size: how big is "buf"?
 *
 * Devices have their strings in UTF-16LE, see usb_get_string(). Characters that
 * aren't part of ISO 8859-1 are replaced by a question mark. It's the string for
 * the first language that the device has.
 *
 * This waits, so completion functions may not call it.
 *
 * Returns length of the string (>= 0) or usb_control_msg status (< 0).
 */
int usb_string(struct usb_device* dev, int index, char* buf, size_t size) {
    uint8_t* descriptor;
    int      result;

    if (size == 0 || !buf || index == 0) {
        return -EINVAL;
    }
    buf[0]     = 0;
    descriptor = malloc(MAX_STRING_DESCRIPTOR);
    if (!descriptor) {
        return -ENOMEM;
    }

    result = read_language(dev, descriptor);
    if (result == 0) {
        result = read_string_descriptor(dev, index, descriptor);
    }
    if (result >= 0) {
        result = copy_string(buf, size, descriptor, result);
    }
    free(descriptor);
    return result;
}
