// SPDX-License-Identifier: GPL-2.0-or-later

/*
 *  Copyright (c) 2002 Steven Toth <steve@toth.demon.co.uk>
 *
 *  The infrared receiver of the DVD remote.
 *
 *  This work was derived from the usbkbd.c kernel module.
 */

#include "xremote.h"
#include "drivers/usb/core/usb.h"
#include <stdlib.h>

#define BUFFER_LENGTH 8

/* In the last two bytes of what's received. It's larger if the key was just pressed, otherwise it's being held down. */
#define XREMOTE_REPEAT_MAX 0x41

uint16_t current_remote_key;
bool     remotekeyIsRepeat;
uint32_t remoteKeyTime;

struct xremote_info {
    struct urb* urb;
    uint8_t     irpkt[BUFFER_LENGTH];
};

/* What the receiver sends for a key, 6 bytes. Play for example is 00 06 ea 0a 40 00:
 *   0-1  always the same
 *   2-3  the key, see RC_KEY_PLAY
 *   4-5  tells if the key was just pressed, the low byte is first
 */
static void xremote_received(struct urb* urb) {
    const struct xremote_info* xri = urb->context;

    if (urb->status == -ENOENT || urb->status == -ESHUTDOWN) {
        return; /* Unlinked, the receiver is going away */
    }

    if (urb->status == 0 && urb->actual_length >= 6) {
        remoteKeyTime      = getMS();
        current_remote_key = xri->irpkt[2] << 8 | xri->irpkt[3];
        remotekeyIsRepeat  = (xri->irpkt[4] | xri->irpkt[5] << 8) <= XREMOTE_REPEAT_MAX;
    }
    usb_submit_int_urb(urb);
}

static int xremote_probe(struct usb_interface* intf, const struct usb_device_id* id) {
    struct usb_device*                    udev     = interface_to_usbdev(intf);
    const struct usb_endpoint_descriptor* endpoint = usb_find_int_endpoint(&intf->altsetting[0], USB_DIR_IN);
    struct xremote_info*                  xri;

    if (endpoint == NULL) {
        return -ENODEV;
    }

    xri = calloc(1, sizeof(struct xremote_info));
    if (!xri) {
        return -ENOMEM;
    }
    xri->urb = usb_alloc_urb();
    if (!xri->urb) {
        free(xri);
        return -ENOMEM;
    }

    usb_fill_int_urb(xri->urb, udev,
                     usb_rcvintpipe(udev, endpoint->bEndpointAddress),
                     xri->irpkt, BUFFER_LENGTH, xremote_received,
                     xri, 8);
    if (usb_submit_urb(xri->urb) != 0) {
        usb_free_urb(xri->urb);
        free(xri);
        return -EIO;
    }
    usb_set_intfdata(intf, xri);

    usbprintk("DVD Remote connected\n");
    return 0;
}

static void xremote_disconnect(struct usb_interface* intf) {
    struct xremote_info* xri = usb_get_intfdata(intf);
    usbprintk("DVD Remote disconnected\n");
    usb_unlink_urb(xri->urb);
    usb_free_urb(xri->urb);
    free(xri);
}

static const struct usb_device_id xremote_id_table[] = {
    {USB_DEVICE(0x040b, 0x6521)}, // Gamester Xbox DVD Movie Playback Kit IR
    {USB_DEVICE(0x045e, 0x0284)}, // Microsoft Xbox DVD Movie Playback Kit IR
    {}                            /* Terminating entry */
};

static struct usb_driver xremote_driver = {
    .name       = "XRemote",
    .probe      = xremote_probe,
    .disconnect = xremote_disconnect,
    .id_table   = xremote_id_table,
};

void XRemoteInit(void) {
    current_remote_key = 0;
    usb_register(&xremote_driver);
}
