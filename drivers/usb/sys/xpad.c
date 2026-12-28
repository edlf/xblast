/*
 * Simple XPAD driver for XBOX
 *
 * (c) 2003-07-04, Georg Acher (georg@acher.org)
 *
 * Inspired by linux/drivers/usb/input/xpad.c
 * by Marko Friedemann <mfr@bmx-chemnitz.de>
 *
 * What the Xbox 360 and Xbox One controllers send and need comes from
 * linux/drivers/input/joystick/xpad.c
 *
 */

#include "config.h"
#include "linux/usb.h"
#include "string.h"

// history for the Rising - falling events
unsigned char    xpad_button_history[7];
unsigned char    xpad_state_history;

/* Stores XPAD state */
struct xpad_data XPAD_current;

#define XPAD_PACKET_SIZE      32
#define XPAD_PACKET_SIZE_MAX  64
#define XPAD_POLL_INTERVAL_MS 32

#define XPAD_360_SUBCLASS 0x5d
#define XPAD_ONE_SUBCLASS 0x47

typedef enum {
    XPAD_ORIGINAL,
    XPAD_360, // Wired. Wireless receivers are something else.
    XPAD_ONE, // Also Series X|S
} xpad_type;

struct xpad_info {
    xpad_type     type;
    struct urb   *urb;
    unsigned char data[XPAD_PACKET_SIZE_MAX];

    /* What's sent to the controller, one packet at a time. NULL if it doesn't need any. */
    struct urb   *out_urb;
    unsigned char out_data[XPAD_PACKET_SIZE_MAX];
    bool          is_sending;
    unsigned char next_packet; // In xpad_start_packets
    unsigned char sequence;
    bool          has_started; // Announced itself, or sent something
    bool          is_ack_wanted;
    unsigned char ack_sequence;
};

int xpad_num = 0;

/* First byte of the packets of an Xbox One controller. The next ones are flags,
 * a sequence number and the length of what follows. */
#define GIP_ACK          0x01
#define GIP_ANNOUNCE     0x02
#define GIP_IDENTIFY     0x04
#define GIP_POWER        0x05
#define GIP_AUTHENTICATE 0x06
#define GIP_GUIDE_BUTTON 0x07
#define GIP_RUMBLE       0x09
#define GIP_LED          0x0a
#define GIP_INPUT        0x20

#define GIP_SEQUENCE_OFFSET 2

#define GIP_FLAG_ACK      0x10 // Repeated until it's acknowledged
#define GIP_FLAG_INTERNAL 0x20

/* Sent in that order to the controllers they are for. A vendor of 0 is for all of that type. */
static const struct {
    xpad_type      type;
    unsigned short vendor, product;
    unsigned char  length;
    unsigned char  data[13];
} xpad_start_packets[] = {
    /* Lights the first quarter of the ring, it blinks otherwise */
    {XPAD_360,      0,      0,  3,                                                                                            {0x01, 0x03, 0x02}},

    /* These only start once their identification is acknowledged */
    {XPAD_ONE, 0x0e6f, 0x0165, 13, {GIP_ACK, GIP_FLAG_INTERNAL, 0, 9, 0x00, GIP_IDENTIFY, GIP_FLAG_INTERNAL, 0x3a, 0x00, 0x00, 0x00, 0x80, 0x00}},
    {XPAD_ONE, 0x0f0d, 0x0067, 13, {GIP_ACK, GIP_FLAG_INTERNAL, 0, 9, 0x00, GIP_IDENTIFY, GIP_FLAG_INTERNAL, 0x3a, 0x00, 0x00, 0x00, 0x80, 0x00}},
    /* None of them sends anything before this */
    {XPAD_ONE,      0,      0,  5,                                                                    {GIP_POWER, GIP_FLAG_INTERNAL, 0, 1, 0x00}},
    /* One S and Elite Series 2, if they were last used with Bluetooth */
    {XPAD_ONE, 0x045e, 0x02ea,  5,                                                                 {GIP_POWER, GIP_FLAG_INTERNAL, 0, 0x0f, 0x06}},
    {XPAD_ONE, 0x045e, 0x0b00,  5,                                                                 {GIP_POWER, GIP_FLAG_INTERNAL, 0, 0x0f, 0x06}},
    /* Most of the ones made by PDP need both */
    {XPAD_ONE,      0,      0,  7,                                                          {GIP_LED, GIP_FLAG_INTERNAL, 0, 3, 0x00, 0x01, 0x14}},
    {XPAD_ONE,      0,      0,  6,                                                       {GIP_AUTHENTICATE, GIP_FLAG_INTERNAL, 0, 2, 0x01, 0x00}},
    /* Some made by PowerA have to rumble first. It's stopped before it can be felt. */
    {XPAD_ONE, 0x24c6, 0x541a, 13,                                   {GIP_RUMBLE, 0, 0, 9, 0x00, 0x0f, 0x00, 0x00, 0x1d, 0x1d, 0xff, 0x00, 0x00}},
    {XPAD_ONE, 0x24c6, 0x542a, 13,                                   {GIP_RUMBLE, 0, 0, 9, 0x00, 0x0f, 0x00, 0x00, 0x1d, 0x1d, 0xff, 0x00, 0x00}},
    {XPAD_ONE, 0x24c6, 0x543a, 13,                                   {GIP_RUMBLE, 0, 0, 9, 0x00, 0x0f, 0x00, 0x00, 0x1d, 0x1d, 0xff, 0x00, 0x00}},
    {XPAD_ONE, 0x24c6, 0x541a, 13,                                   {GIP_RUMBLE, 0, 0, 9, 0x00, 0x0f, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}},
    {XPAD_ONE, 0x24c6, 0x542a, 13,                                   {GIP_RUMBLE, 0, 0, 9, 0x00, 0x0f, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}},
    {XPAD_ONE, 0x24c6, 0x543a, 13,                                   {GIP_RUMBLE, 0, 0, 9, 0x00, 0x0f, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}},
};

#define XPAD_START_PACKET_COUNT (sizeof(xpad_start_packets) / sizeof(xpad_start_packets[0]))

static const unsigned char xpad_guide_ack[] = {GIP_ACK, GIP_FLAG_INTERNAL, 0, 9, 0x00, GIP_GUIDE_BUTTON, GIP_FLAG_INTERNAL, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00};

/* Copies the next start packet for this controller. Returns its length, 0 if there are no more. */
static int                 xpad_get_start_packet(struct xpad_info *xpi) {
    const struct usb_device_descriptor *device = &xpi->urb->dev->descriptor;

    while (xpi->next_packet < XPAD_START_PACKET_COUNT) {
        const int n = xpi->next_packet++;

        if (xpad_start_packets[n].type != xpi->type ||
            (xpad_start_packets[n].vendor != 0 &&
             (xpad_start_packets[n].vendor != device->idVendor || xpad_start_packets[n].product != device->idProduct))) {
            continue;
        }

        memcpy(xpi->out_data, xpad_start_packets[n].data, xpad_start_packets[n].length);
        if (xpi->type == XPAD_ONE) {
            if (++xpi->sequence == 0) {
                xpi->sequence = 1;
            }
            xpi->out_data[GIP_SEQUENCE_OFFSET] = xpi->sequence;
        }
        return xpad_start_packets[n].length;
    }
    return 0;
}

/* Sends the next packet if there's any, unless one is still on its way */
static void xpad_send_next(struct xpad_info *xpi) {
    int length;

    if (xpi->out_urb == NULL || xpi->is_sending) {
        return;
    }

    if (xpi->is_ack_wanted) {
        xpi->is_ack_wanted = false;
        length             = sizeof(xpad_guide_ack);
        memcpy(xpi->out_data, xpad_guide_ack, length);
        xpi->out_data[GIP_SEQUENCE_OFFSET] = xpi->ack_sequence;
    } else {
        length = xpad_get_start_packet(xpi);
    }

    if (length != 0) {
        xpi->out_urb->transfer_buffer_length = length;
        xpi->is_sending                      = usb_submit_urb(xpi->out_urb) == 0;
    }
}

static void xpad_out_irq(struct urb *urb) {
    struct xpad_info *xpi = urb->context;

    xpi->is_sending       = false;
    if (urb->status != -ENOENT && urb->status != -ESHUTDOWN) {
        xpad_send_next(xpi);
    }
}

static short xpad_get_short(const unsigned char *data) {
    return (short)(data[1] << 8 | data[0]);
}

static unsigned char xpad_get_key(unsigned char buttons, unsigned char mask) {
    return (buttons & mask) ? 0xff : 0;
}

static void xpad_read_original(struct xpad_data *xp, const unsigned char *data) {
    xp->stick_left_x  = xpad_get_short(&data[12]);
    xp->stick_left_y  = xpad_get_short(&data[14]);
    xp->stick_right_x = xpad_get_short(&data[16]);
    xp->stick_right_y = xpad_get_short(&data[18]);
    xp->trig_left     = data[10];
    xp->trig_right    = data[11];
    xp->pad           = data[2] & 0xf;
    xp->state         = (data[2] >> 4) & 0xf;
    xp->keys[0]       = data[4]; // a
    xp->keys[1]       = data[5]; // b
    xp->keys[2]       = data[6]; // x
    xp->keys[3]       = data[7]; // y
    xp->keys[4]       = data[8]; // black
    xp->keys[5]       = data[9]; // white
}

/* The newer ones have bumpers where the original controller has Black and White:
 * the right one is Black and the left one White, like in the games running on an Xbox 360. */
static void xpad_read_360(struct xpad_data *xp, const unsigned char *data, int length) {
    if (length < 14 || data[0] != 0x00) {
        return; // Not about the buttons
    }

    xp->stick_left_x  = xpad_get_short(&data[6]);
    xp->stick_left_y  = xpad_get_short(&data[8]);
    xp->stick_right_x = xpad_get_short(&data[10]);
    xp->stick_right_y = xpad_get_short(&data[12]);
    xp->trig_left     = data[4];
    xp->trig_right    = data[5];
    xp->pad           = data[2] & 0xf;
    xp->state         = (data[2] >> 4) & 0xf;
    xp->keys[0]       = xpad_get_key(data[3], 0x10); // a
    xp->keys[1]       = xpad_get_key(data[3], 0x20); // b
    xp->keys[2]       = xpad_get_key(data[3], 0x40); // x
    xp->keys[3]       = xpad_get_key(data[3], 0x80); // y
    xp->keys[4]       = xpad_get_key(data[3], 0x02); // right bumper
    xp->keys[5]       = xpad_get_key(data[3], 0x01); // left bumper
}

static void xpad_read_one(struct xpad_info *xpi, struct xpad_data *xp, const unsigned char *data, int length) {
    if (length < 4) {
        return;
    }

    if (data[0] == GIP_GUIDE_BUTTON && data[1] == (GIP_FLAG_ACK | GIP_FLAG_INTERNAL)) {
        xpi->is_ack_wanted = true;
        xpi->ack_sequence  = data[GIP_SEQUENCE_OFFSET];
        xpad_send_next(xpi);
    } else if (data[0] == GIP_ANNOUNCE && xpi->has_started == false) {
        /* Some ignore what they got before this. Only once, in case it announces itself again because of it. */
        xpi->has_started = true;
        xpi->next_packet = 0;
        xpad_send_next(xpi);
    } else if (data[0] == GIP_INPUT && length >= 18) {
        xpi->has_started  = true;
        xp->stick_left_x  = xpad_get_short(&data[10]);
        xp->stick_left_y  = xpad_get_short(&data[12]);
        xp->stick_right_x = xpad_get_short(&data[14]);
        xp->stick_right_y = xpad_get_short(&data[16]);
        xp->trig_left     = (data[6] | (data[7] & 3) << 8) >> 2; // 10 bits
        xp->trig_right    = (data[8] | (data[9] & 3) << 8) >> 2;
        xp->pad           = data[5] & 0xf;
        xp->state         = ((data[4] >> 2) & 0x3) | ((data[5] >> 4) & 0xc);
        xp->keys[0]       = xpad_get_key(data[4], 0x10); // a
        xp->keys[1]       = xpad_get_key(data[4], 0x20); // b
        xp->keys[2]       = xpad_get_key(data[4], 0x40); // x
        xp->keys[3]       = xpad_get_key(data[4], 0x80); // y
        xp->keys[4]       = xpad_get_key(data[5], 0x20); // right bumper
        xp->keys[5]       = xpad_get_key(data[5], 0x10); // left bumper
    }
}

/*------------------------------------------------------------------------*/
static void xpad_irq(struct urb *urb) {
    struct xpad_info *xpi = urb->context;

    /* All the controllers share this entry */
    struct xpad_data *xp  = &XPAD_current;

    switch (urb->status) {
    case 0:
        break;
    case -ENOENT:
    case -ESHUTDOWN:
        /* Unlinked, the controller is going away */
        return;
    default:
        /* Transfer error, there is no new data */
        usb_submit_urb(urb);
        return;
    }

    switch (xpi->type) {
    case XPAD_ORIGINAL:
        xpad_read_original(xp, xpi->data);
        break;
    case XPAD_360:
        xpad_read_360(xp, xpi->data, urb->actual_length);
        break;
    case XPAD_ONE:
        xpad_read_one(xpi, xp, xpi->data, urb->actual_length);
        break;
    }
    usb_submit_urb(urb);
}
/*------------------------------------------------------------------------*/
static void xpad_free(struct xpad_info *xpi) {
    usb_free_urb(xpi->urb);
    usb_free_urb(xpi->out_urb);
    free(xpi);
}

static struct usb_endpoint_descriptor *xpad_find_endpoint(struct usb_host_interface *setting, unsigned char direction) {
    for (int i = 0; i < setting->desc.bNumEndpoints; i++) {
        struct usb_endpoint_descriptor *endpoint = &setting->endpoint[i].desc;

        if ((endpoint->bEndpointAddress & USB_DIR_IN) == direction &&
            (endpoint->bmAttributes & USB_ENDPOINT_XFERTYPE_MASK) == USB_ENDPOINT_XFER_INT) {
            return endpoint;
        }
    }
    return NULL;
}

static xpad_type xpad_get_type(const struct usb_device_id *id) {
    switch (id->bInterfaceSubClass) { // 0 if it was found by its product
    case XPAD_360_SUBCLASS:
        return XPAD_360;
    case XPAD_ONE_SUBCLASS:
        return XPAD_ONE;
    default:
        return XPAD_ORIGINAL;
    }
}

static int xpad_probe(struct usb_interface *intf, const struct usb_device_id *id) {
    struct usb_device              *udev    = interface_to_usbdev(intf);
    struct usb_host_interface      *setting = &intf->altsetting[0];
    struct usb_endpoint_descriptor *in, *out = NULL;
    struct xpad_info               *xpi;
    const xpad_type                 type = xpad_get_type(id);
    usbprintk("entering xpad_probe\n");

    if (setting->desc.bNumEndpoints < 1) {
        return -ENODEV;
    }

    if (type == XPAD_ORIGINAL) {
        in = &setting->endpoint[0].desc;
    } else {
        in  = xpad_find_endpoint(setting, USB_DIR_IN);
        out = xpad_find_endpoint(setting, USB_DIR_OUT);
    }
    if (in == NULL) {
        return -ENODEV;
    }
    /* The other interfaces look the same, they are for the headset and accessories */
    if (type == XPAD_ONE && (out == NULL || setting->desc.bInterfaceNumber != 0)) {
        return -ENODEV;
    }

    xpi = malloc(sizeof(struct xpad_info));
    if (!xpi) {
        return -1;
    }
    memset(xpi, 0, sizeof(struct xpad_info));

    xpi->type = type;
    xpi->urb  = usb_alloc_urb();
    if (out != NULL) {
        xpi->out_urb = usb_alloc_urb();
    }
    if (!xpi->urb || (out != NULL && !xpi->out_urb)) {
        xpad_free(xpi);
        return -1;
    }

    if (type == XPAD_360) {
        /* Some copies don't start before they are asked for this. The others may not know about it. */
        usb_control_msg(udev, usb_rcvctrlpipe(udev, 0), 0x01, USB_DIR_IN | USB_TYPE_VENDOR | USB_RECIP_INTERFACE,
                        0x100, 0, xpi->data, 20, 25);
    }

    usb_fill_int_urb(xpi->urb, udev,
                     usb_rcvintpipe(udev, in->bEndpointAddress),
                     xpi->data, in->wMaxPacketSize > XPAD_PACKET_SIZE ? XPAD_PACKET_SIZE_MAX : XPAD_PACKET_SIZE, xpad_irq,
                     xpi, type == XPAD_ORIGINAL || in->bInterval == 0 ? XPAD_POLL_INTERVAL_MS : in->bInterval);
    if (usb_submit_urb(xpi->urb) != 0) {
        xpad_free(xpi);
        return -EIO;
    }

    if (out != NULL) {
        usb_fill_int_urb(xpi->out_urb, udev,
                         usb_sndintpipe(udev, out->bEndpointAddress),
                         xpi->out_data, 0, xpad_out_irq,
                         xpi, out->bInterval == 0 ? XPAD_POLL_INTERVAL_MS : out->bInterval);
        xpad_send_next(xpi);
    }

    usb_set_intfdata(intf, xpi);
    usbprintk("XPAD #%i connected\n", xpad_num);
    xpad_num++;
    return 0;
}
/*------------------------------------------------------------------------*/
static void xpad_disconnect(struct usb_interface *intf) {
    struct xpad_info *xpi = usb_get_intfdata(intf);
    /* In that order: what's received can lead to something being sent */
    usb_unlink_urb(xpi->urb);
    usb_unlink_urb(xpi->out_urb);
    xpad_free(xpi);
    /* Release anything that was held, all the controllers share this entry */
    memset(&XPAD_current, 0, sizeof(struct xpad_data));
    xpad_num--;
}
/*------------------------------------------------------------------------*/
// Taken from X-CHanger 2.5 source code. Will add mine in the future, I promise...
static struct usb_device_id xpad_ids[] = {
    // Xbox 360 controllers of any maker
    {USB_INTERFACE_INFO(USB_CLASS_VENDOR_SPEC, XPAD_360_SUBCLASS, 0x01)},
    // Same for Xbox One and Series X|S
    {USB_INTERFACE_INFO(USB_CLASS_VENDOR_SPEC, XPAD_ONE_SUBCLASS, 0xd0)},

    // Original ones
    {USB_DEVICE(0x044f, 0x0f07)}, // Thrustmaster, Inc. Controller
    {USB_DEVICE(0x045e, 0x0202)}, // Microsoft Xbox Controller
    {USB_DEVICE(0x045e, 0x0285)}, // Microsoft Xbox Controller S
    {USB_DEVICE(0x045e, 0x0287)}, // Microsoft XBox Controller S
    {USB_DEVICE(0x045e, 0x0289)}, // Microsoft Xbox Controller S
    {USB_DEVICE(0x046d, 0xca84)}, // Logitech Cordless Controller for Xbox
    {USB_DEVICE(0x046d, 0xca88)}, // Logitech Compact Controller for Xbox
    {USB_DEVICE(0x05fd, 0x1007)}, // ???Mad Catz Controller???
    {USB_DEVICE(0x05fd, 0x107a)}, // InterAct PowerPad Pro
    {USB_DEVICE(0x0738, 0x4516)}, // Mad Catz Control Pad
    {USB_DEVICE(0x0738, 0x4522)}, // Mad Catz LumiCON
    {USB_DEVICE(0x0738, 0x4526)}, // Mad Catz Control Pad Pro
    {USB_DEVICE(0x0738, 0x4536)}, // Mad Catz MicroCON
    {USB_DEVICE(0x0738, 0x4540)}, // Mad Catz Beat Pad
    {USB_DEVICE(0x0738, 0x4556)}, // Mad Catz Lynx Wireless Controller
    {USB_DEVICE(0x0738, 0x6040)}, // Mad Catz Beat Pad pro
    {USB_DEVICE(0x0c12, 0x8802)}, // Zeroplus, Hama, Bigben
    {USB_DEVICE(0x0c12, 0x8809)}, // Level Six Xbox DDR Dancepad
    {USB_DEVICE(0x0c12, 0x880a)}, // 2-Tech Crystal Controller
    {USB_DEVICE(0x0c12, 0x8810)}, // Zeroplus Xbox Controller
    {USB_DEVICE(0x0c12, 0x9902)}, // HAMA VibraX - *FAULTY HARDWARE*
    {USB_DEVICE(0x0e4c, 0x1097)}, // Radica Gamester Controller
    {USB_DEVICE(0x0e4c, 0x2390)}, // Radica Games Jtech Controller
    {USB_DEVICE(0x0e6f, 0x0003)}, // Logic3 Freebird wireless Controller
    {USB_DEVICE(0x0e6f, 0x0005)}, // Eclipse wireless Controller
    {USB_DEVICE(0x0e6f, 0x0006)}, // Edge wireless Controller
    {USB_DEVICE(0x0e8f, 0x0201)}, // SmartJoy Frag Xpad/PS2 adaptor
    {USB_DEVICE(0x0e8f, 0x3008)}, // Generic xbox control (dealextreme)
    {USB_DEVICE(0x0f30, 0x0107)}, // Hama Thunder
    {USB_DEVICE(0x0f30, 0x0202)}, // Joytech Advanced Controller
    {USB_DEVICE(0x0f30, 0x0208)}, // Hama Thunder
    {USB_DEVICE(0x0f30, 0x8888)}, // BigBen XBMiniPad Controller
    {USB_DEVICE(0x102c, 0xff0c)}, // Joytech Wireless Advanced Controller
    {USB_DEVICE(0x10c6, 0x8015)}, // Intec Cyber Shock
    {USB_DEVICE(0x12ab, 0x8809)}, // Xbox DDR dancepad
    {USB_DEVICE(0xffff, 0xffff)}, // Chinese-made Xbox Controller
    {USB_DEVICE(0x0000, 0xb1a5)}, // Cheap Chinese-made Xbox Controller
    {}                            // Terminating entry
};


static struct usb_driver xpad_driver = {
    .name       = "XPAD",
    .probe      = xpad_probe,
    .disconnect = xpad_disconnect,
    .id_table   = xpad_ids,
};

void XPADInit(void) {
    memset(&XPAD_current, 0, sizeof(struct xpad_data));
    memset(&xpad_button_history, 0, sizeof(xpad_button_history));
    xpad_state_history = 0;

    usbprintk("XPAD probe %p\n", xpad_probe);
    if (usb_register(&xpad_driver) < 0) {
        usbprintk("Unable to register XPAD driver\n");
        return;
    }
}
