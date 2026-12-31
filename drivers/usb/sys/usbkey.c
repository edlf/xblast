// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * Simple USB HID boot protocol keyboard driver for XBOX
 */

#include "usbkey.h"
#include "drivers/usb/core/usb.h"
#include "drivers/video/ScreenSaver.h"
#include <stdlib.h>

/* HID class requests, see HID 1.11 section 7.2 */
#define HID_REQ_SET_IDLE     0x0A
#define HID_REQ_SET_PROTOCOL 0x0B
#define HID_BOOT_PROTOCOL    0

/* Boot protocol report: modifiers, reserved, then up to 6 pressed keys */
#define KBD_REPORT_LENGTH 8
#define KBD_FIRST_KEY     2
#define KBD_NUM_KEYS      (KBD_REPORT_LENGTH - KBD_FIRST_KEY)

/* Usages 0 to 3 are "no key" and error codes (e.g. 1 = too many keys pressed) */
#define KBD_FIRST_VALID_USAGE 4

/* Left and right shift, in the modifiers */
#define KBD_SHIFT_MASK 0x22

#define KBD_USAGE_A       0x04
#define KBD_USAGE_Z       0x1d
#define KBD_USAGE_SLASH   0x38 /* The last one of the main keys that types something */
#define KBD_USAGE_KP_1ST  0x54
#define KBD_USAGE_KP_LAST 0x63

/* Must hold a full packet, whatever the size of the endpoint (64 is the full
 * speed maximum). A device sending more than we asked for halts the endpoint. */
#define KBD_BUFFER_LENGTH 64

/* A key press nobody asked for is dropped after this delay. Otherwise it would
 * be delivered to whichever menu comes next, a confirmation dialog for example. */
#define KBD_EVENT_LIFETIME_MS 500

struct usb_kbd_info {
    struct urb* urb;
    uint8_t     keys[KBD_NUM_KEYS]; /* Keys held in the previous report */
    uint8_t     buffer[KBD_BUFFER_LENGTH];
};

/* Last key pressed, 0 when there is none */
static volatile uint8_t  pending_key;
static volatile uint32_t pending_key_time;
static volatile bool     pending_key_shift;

/* When any key was pressed, for the screen saver */
static volatile uint32_t last_used_time;

/* Keys down in the last report received */
static volatile uint8_t  held_keys[KBD_NUM_KEYS];

uint8_t                  UsbKeyBoardPeekKey(void) {
    if (isScreenSaverShown()) {
        return 0; /* It only ends the screen saver */
    }
    if (pending_key && getElapsedTimeSince(pending_key_time) > KBD_EVENT_LIFETIME_MS) {
        pending_key = 0;
    }

    return pending_key;
}

void UsbKeyBoardConsumeKey(void) {
    pending_key = 0;
}

static char usb_kbd_get_character(uint8_t key, bool shift) {
    /* From 1 to /. The # and ~ key next to Enter is only on non-US keyboards, where it's the same as the \ one. */
    static const char normal[]  = "1234567890\n\x1b\b\0 -=[]\\\\;'`,./";
    static const char shifted[] = "!@#$%^&*()\n\x1b\b\0 _+{}||:\"~<>?";
    static const char keypad[]  = "/*-+\n1234567890.";

    if (key >= KBD_USAGE_A && key <= KBD_USAGE_Z) {
        return (shift ? 'A' : 'a') + key - KBD_USAGE_A;
    }
    if (key > KBD_USAGE_Z && key <= KBD_USAGE_SLASH) {
        return (shift ? shifted : normal)[key - KBD_USAGE_Z - 1];
    }
    if (key >= KBD_USAGE_KP_1ST && key <= KBD_USAGE_KP_LAST) {
        return keypad[key - KBD_USAGE_KP_1ST];
    }
    return 0;
}

char UsbKeyBoardGetCharacter(void) {
    const char character = usb_kbd_get_character(UsbKeyBoardPeekKey(), pending_key_shift);

    if (character != 0) {
        UsbKeyBoardConsumeKey();
    }
    return character;
}

bool UsbKeyBoardWasUsed(void) {
    return getElapsedTimeSince(last_used_time) <= KBD_EVENT_LIFETIME_MS;
}

bool UsbKeyBoardIsKeyHeld(uint8_t key) {
    for (int i = 0; i < KBD_NUM_KEYS; i++) {
        if (key && held_keys[i] == key) {
            return true;
        }
    }

    return false;
}

static void usb_kbd_set_held_keys(const uint8_t* keys) {
    for (int i = 0; i < KBD_NUM_KEYS; i++) {
        held_keys[i] = keys ? keys[i] : 0;
    }
}

static void usb_kbd_process_report(struct usb_kbd_info* kbd, int length) {
    uint8_t keys[KBD_NUM_KEYS] = {0};

    if (length <= KBD_FIRST_KEY) {
        return;
    }
    if (length > KBD_REPORT_LENGTH) {
        length = KBD_REPORT_LENGTH;
    }
    memcpy(keys, &kbd->buffer[KBD_FIRST_KEY], length - KBD_FIRST_KEY);

    if (kbd->buffer[0]) { /* Shift, Ctrl and Alt aren't in the list of keys */
        last_used_time = getMS();
    }

    /* Too many keys pressed, the report doesn't tell which ones */
    if (keys[0] && keys[0] < KBD_FIRST_VALID_USAGE) {
        return;
    }

    /* Only keys that weren't in the previous report were just pressed */
    for (int i = 0; i < KBD_NUM_KEYS; i++) {
        bool held = false;

        if (keys[i] < KBD_FIRST_VALID_USAGE) {
            continue;
        }
        for (int j = 0; j < KBD_NUM_KEYS; j++) {
            if (kbd->keys[j] == keys[i]) {
                held = true;
                break;
            }
        }
        if (!held) {
            pending_key_time  = getMS();
            last_used_time    = pending_key_time;
            pending_key_shift = (kbd->buffer[0] & KBD_SHIFT_MASK) != 0;
            pending_key       = keys[i];
        }
    }

    memcpy(kbd->keys, keys, sizeof(kbd->keys));
    usb_kbd_set_held_keys(keys);
}

static void usb_kbd_received(struct urb* urb) {
    switch (urb->status) {
    case 0:
        usb_kbd_process_report(urb->context, urb->actual_length);
        break;
    case -ENOENT:
    case -ESHUTDOWN:
        /* Unlinked, the keyboard is going away */
        return;
    default:
        /* Transfer error, try again. If the keyboard was unplugged, the
         * hub driver will notice and unlink us. */
        break;
    }

    usb_submit_int_urb(urb);
}

static int usb_kbd_set_request(struct usb_device* udev, uint8_t request, uint16_t value, int ifnum) {
    return usb_control_msg(udev, usb_sndctrlpipe(udev, 0), request,
                           USB_TYPE_CLASS | USB_RECIP_INTERFACE, value, ifnum, NULL, 0, 1000);
}

static void usb_kbd_free(struct usb_kbd_info* usbk) {
    usb_free_urb(usbk->urb);
    free(usbk);
}

/* Returns 0 if it worked */
static int usb_kbd_start(struct usb_kbd_info* usbk, struct usb_device* udev, int ifnum, const struct usb_endpoint_descriptor* endpoint) {
    const uint32_t pipe   = usb_rcvintpipe(udev, endpoint->bEndpointAddress);
    int            length = usb_maxpacket(udev, pipe, usb_pipeout(pipe));

    if (length > KBD_BUFFER_LENGTH) {
        length = KBD_BUFFER_LENGTH;
    }

    /* Keyboards start in report protocol, where the report layout is up to the
     * manufacturer. Boot protocol is the one with the fixed 8 byte report. */
    usb_kbd_set_request(udev, HID_REQ_SET_PROTOCOL, HID_BOOT_PROTOCOL, ifnum);
    /* Only report changes. Optional for the device, so failing is fine. */
    usb_kbd_set_request(udev, HID_REQ_SET_IDLE, 0, ifnum);

    usb_fill_int_urb(usbk->urb, udev, pipe, usbk->buffer, length, usb_kbd_received,
                     usbk, endpoint->bInterval ? endpoint->bInterval : 8);
    return usb_submit_urb(usbk->urb);
}

static int usb_kbd_probe(struct usb_interface* intf, const struct usb_device_id* id) {
    const struct usb_host_interface*      setting  = intf->altsetting;
    const struct usb_endpoint_descriptor* endpoint = usb_find_int_endpoint(setting, USB_DIR_IN);
    struct usb_kbd_info*                  usbk;

    if (!endpoint) {
        return -ENODEV;
    }

    usbk = calloc(1, sizeof(struct usb_kbd_info));
    if (!usbk) {
        return -ENOMEM;
    }
    usbk->urb = usb_alloc_urb();
    if (!usbk->urb) {
        usb_kbd_free(usbk);
        return -ENOMEM;
    }
    if (usb_kbd_start(usbk, interface_to_usbdev(intf), setting->desc.bInterfaceNumber, endpoint)) {
        usb_kbd_free(usbk);
        return -EIO;
    }

    usb_set_intfdata(intf, usbk);
    usbprintk("USB Keyboard Connected\n");
    return 0;
}

static void usb_kbd_disconnect(struct usb_interface* intf) {
    struct usb_kbd_info* usbk = usb_get_intfdata(intf);

    usbprintk("Keyboard disconnected\n");
    if (!usbk) {
        return;
    }

    usb_set_intfdata(intf, NULL);
    usb_unlink_urb(usbk->urb);
    usb_kbd_free(usbk);
    pending_key = 0;
    usb_kbd_set_held_keys(NULL);
}

static const struct usb_device_id usb_kbd_id_table[] = {
    {USB_INTERFACE_INFO(3, 1, 1)},
    {} /* Terminating entry */
};

static struct usb_driver usb_kbd_driver = {
    .name       = "keyboard",
    .probe      = usb_kbd_probe,
    .disconnect = usb_kbd_disconnect,
    .id_table   = usb_kbd_id_table,
};

void UsbKeyBoardInit(void) {
    pending_key = 0;
    usb_kbd_set_held_keys(NULL);
    usb_register(&usb_kbd_driver);
}
