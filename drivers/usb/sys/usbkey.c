/*
 * Simple USB HID boot protocol keyboard driver for XBOX
 */

#include "usbkey.h"
#include "../usb_wrapper.h"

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
    struct urb   *urb;
    unsigned char keys[KBD_NUM_KEYS]; /* Keys held in the previous report */
    unsigned char buffer[KBD_BUFFER_LENGTH];
};

/* Last key pressed, 0 when there is none */
static volatile unsigned char pending_key;
static volatile unsigned int  pending_key_time;
static volatile bool          pending_key_shift;

/* Keys down in the last report received */
static volatile unsigned char held_keys[KBD_NUM_KEYS];

unsigned char                 UsbKeyBoardPeekKey(void) {
    if (pending_key && getElapsedTimeSince(pending_key_time) > KBD_EVENT_LIFETIME_MS) {
        pending_key = 0;
    }

    return pending_key;
}

void UsbKeyBoardConsumeKey(void) {
    pending_key = 0;
}

static char usb_kbd_get_character(unsigned char key, bool shift) {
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

bool UsbKeyBoardIsKeyHeld(unsigned char key) {
    for (int i = 0; i < KBD_NUM_KEYS; i++) {
        if (key && held_keys[i] == key) {
            return true;
        }
    }

    return false;
}

static void usb_kbd_set_held_keys(const unsigned char *keys) {
    for (int i = 0; i < KBD_NUM_KEYS; i++) {
        held_keys[i] = keys ? keys[i] : 0;
    }
}

static void usb_kbd_process_report(struct usb_kbd_info *kbd, int length) {
    unsigned char keys[KBD_NUM_KEYS] = {0};

    if (length <= KBD_FIRST_KEY) {
        return;
    }
    if (length > KBD_REPORT_LENGTH) {
        length = KBD_REPORT_LENGTH;
    }
    memcpy(keys, &kbd->buffer[KBD_FIRST_KEY], length - KBD_FIRST_KEY);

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
            pending_key_shift = (kbd->buffer[0] & KBD_SHIFT_MASK) != 0;
            pending_key       = keys[i];
        }
    }

    memcpy(kbd->keys, keys, sizeof(kbd->keys));
    usb_kbd_set_held_keys(keys);
}

static void usb_kbd_irq(struct urb *urb, struct pt_regs *regs) {
    switch (urb->status) {
    case 0:
        usb_kbd_process_report(urb->context, urb->actual_length);
        break;
    case -ENOENT:
    case -ECONNRESET:
    case -ESHUTDOWN:
        /* Unlinked, the keyboard is going away */
        return;
    default:
        /* Transfer error, try again. If the keyboard was unplugged, the
         * hub driver will notice and unlink us. */
        break;
    }

    usb_submit_urb(urb, GFP_ATOMIC);
}

static int usb_kbd_set_request(struct usb_device *udev, unsigned char request, unsigned short value, int ifnum) {
    return usb_control_msg(udev, usb_sndctrlpipe(udev, 0), request,
                           USB_TYPE_CLASS | USB_RECIP_INTERFACE, value, ifnum, NULL, 0, HZ);
}

static int usb_kbd_probe(struct usb_interface *intf, const struct usb_device_id *id) {
    struct usb_device              *udev      = interface_to_usbdev(intf);
    struct usb_host_interface      *setting   = &intf->altsetting[intf->act_altsetting];
    struct usb_endpoint_descriptor *ep_irq_in = NULL;
    struct usb_kbd_info            *usbk;
    unsigned int                    pipe;
    int                             length;

    for (int i = 0; i < setting->desc.bNumEndpoints; i++) {
        struct usb_endpoint_descriptor *ep = &setting->endpoint[i].desc;

        if ((ep->bEndpointAddress & USB_DIR_IN) &&
            (ep->bmAttributes & USB_ENDPOINT_XFERTYPE_MASK) == USB_ENDPOINT_XFER_INT) {
            ep_irq_in = ep;
            break;
        }
    }
    if (!ep_irq_in) {
        return -ENODEV;
    }

    usbk = kmalloc(sizeof(struct usb_kbd_info), GFP_KERNEL);
    if (!usbk) {
        return -ENOMEM;
    }
    memset(usbk, 0, sizeof(struct usb_kbd_info));

    usbk->urb = usb_alloc_urb(GFP_KERNEL);
    if (!usbk->urb) {
        kfree(usbk);
        return -ENOMEM;
    }

    /* Keyboards start in report protocol, where the report layout is up to the
     * manufacturer. Boot protocol is the one with the fixed 8 byte report. */
    usb_kbd_set_request(udev, HID_REQ_SET_PROTOCOL, HID_BOOT_PROTOCOL, setting->desc.bInterfaceNumber);
    /* Only report changes. Optional for the device, so failing is fine. */
    usb_kbd_set_request(udev, HID_REQ_SET_IDLE, 0, setting->desc.bInterfaceNumber);

    pipe   = usb_rcvintpipe(udev, ep_irq_in->bEndpointAddress);
    length = usb_maxpacket(udev, pipe, usb_pipeout(pipe));
    if (length > KBD_BUFFER_LENGTH) {
        length = KBD_BUFFER_LENGTH;
    }

    usb_fill_int_urb(usbk->urb, udev, pipe, usbk->buffer, length, usb_kbd_irq,
                     usbk, ep_irq_in->bInterval ? ep_irq_in->bInterval : 8);

    usb_set_intfdata(intf, usbk);
    if (usb_submit_urb(usbk->urb, GFP_ATOMIC)) {
        usb_set_intfdata(intf, NULL);
        usb_free_urb(usbk->urb);
        kfree(usbk);
        return -EIO;
    }

    usbprintk("USB Keyboard Connected\n");
    return 0;
}


static void usb_kbd_disconnect(struct usb_interface *intf) {
    struct usb_kbd_info *usbk = usb_get_intfdata(intf);

    usbprintk("Keyboard disconnected\n ");
    if (!usbk) {
        return;
    }

    usb_set_intfdata(intf, NULL);
    usb_unlink_urb(usbk->urb);
    usb_free_urb(usbk->urb);
    kfree(usbk);
    pending_key = 0;
    usb_kbd_set_held_keys(NULL);
}

static struct usb_device_id usb_kbd_id_table[] = {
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
    usbprintk("Keyboard probe %p ", usb_kbd_probe);
    if (usb_register(&usb_kbd_driver) < 0) {
        err("Unable to register Keyboard driver");
        return;
    }
}

void UsbKeyBoardRemove(void) {
    usb_deregister(&usb_kbd_driver);
}
