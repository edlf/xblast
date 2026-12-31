// SPDX-License-Identifier: GPL-2.0-only

/*
 * drivers/usb/usb.c
 *
 * (C) Copyright Linus Torvalds 1999
 * (C) Copyright Johannes Erdfelt 1999-2001
 * (C) Copyright Andreas Gal 1999
 * (C) Copyright Gregory P. Smith 1999
 * (C) Copyright Deti Fliegl 1999 (new USB architecture)
 * (C) Copyright Randy Dunlap 2000
 * (C) Copyright David Brownell 2000-2001 (kernel hotplug, usb_device_id,
     more docs, etc)
 * (C) Copyright Yggdrasil Computing, Inc. 2000
 *     (usb_device_id matching changes by Adam J. Richter)
 * (C) Copyright Greg Kroah-Hartman 2002-2003
 *
 * NOTE! This is not actually a driver at all, rather this is
 * just a collection of helper routines that implement the
 * generic USB things that the real drivers can use..
 *
 * Think of this as a "USB library" rather than anything else.
 * It should be considered a slave, with no callbacks. Callbacks
 * are evil.
 */

#include "usb.h"
#include "hcd.h"
#include <stdlib.h>

#define MAX_DRIVERS 8
#define MAX_ADDRESS 127
#define STRING_SIZE 256

static struct usb_driver* usb_drivers[MAX_DRIVERS];
static int                usb_driver_count;

/* The driver is offered every interface found from now on, after the drivers registered before it */
void                      usb_register(struct usb_driver* new_driver) {
    if (usb_driver_count >= MAX_DRIVERS) {
        usbprintk("too many drivers for %s\n", new_driver->name);
        return;
    }

    usbprintk("driver %i: %s\n", usb_driver_count, new_driver->name);
    usb_drivers[usb_driver_count++] = new_driver;
}

/* Only looks at what's selected by match_flags */
static bool usb_is_match(const struct usb_device_descriptor*    device,
                         const struct usb_interface_descriptor* interface,
                         const struct usb_device_id*            id) {
    const uint16_t flags = id->match_flags;

    if ((flags & USB_DEVICE_ID_MATCH_VENDOR) && id->idVendor != device->idVendor) {
        return false;
    }
    if ((flags & USB_DEVICE_ID_MATCH_PRODUCT) && id->idProduct != device->idProduct) {
        return false;
    }
    if ((flags & USB_DEVICE_ID_MATCH_DEV_CLASS) && id->bDeviceClass != device->bDeviceClass) {
        return false;
    }
    if ((flags & USB_DEVICE_ID_MATCH_INT_CLASS) && id->bInterfaceClass != interface->bInterfaceClass) {
        return false;
    }
    if ((flags & USB_DEVICE_ID_MATCH_INT_SUBCLASS) && id->bInterfaceSubClass != interface->bInterfaceSubClass) {
        return false;
    }
    if ((flags & USB_DEVICE_ID_MATCH_INT_PROTOCOL) && id->bInterfaceProtocol != interface->bInterfaceProtocol) {
        return false;
    }
    return true;
}

/* The first one in the table of the driver that fits, NULL if there's none */
static const struct usb_device_id* usb_match_id(const struct usb_interface* interface, const struct usb_device_id* id) {
    for (; id->match_flags; id++) {
        if (usb_is_match(&interface->usb_dev->descriptor, &interface->altsetting[0].desc, id)) {
            return id;
        }
    }
    return NULL;
}

/* Its first interrupt endpoint of that direction, NULL if there's none */
const struct usb_endpoint_descriptor* usb_find_int_endpoint(const struct usb_host_interface* setting, uint8_t direction) {
    for (int i = 0; i < setting->desc.bNumEndpoints; i++) {
        const struct usb_endpoint_descriptor* endpoint = &setting->endpoint[i];

        if ((endpoint->bEndpointAddress & USB_DIR_IN) == direction &&
            (endpoint->bmAttributes & USB_ENDPOINT_XFERTYPE_MASK) == USB_ENDPOINT_XFER_INT) {
            return endpoint;
        }
    }
    return NULL;
}

/* Looks for a driver. The first one to accept the interface owns it. Offering it
 * to others afterwards would let them overwrite the private data of the owner. */
static void usb_bind_interface(struct usb_interface* intf) {
    for (int i = 0; i < usb_driver_count; i++) {
        struct usb_driver*          driver = usb_drivers[i];
        const struct usb_device_id* id     = usb_match_id(intf, driver->id_table);

        if (id && driver->probe(intf, id) == 0) {
            usbprintk("%s: used by driver %s\n", intf->usb_dev->name, driver->name);
            intf->driver = driver;
            return;
        }
    }
    usbprintk("%s: no driver\n", intf->usb_dev->name);
}

static void usb_unbind_interface(struct usb_interface* intf) {
    if (!intf->driver) {
        return;
    }

    intf->driver->disconnect(intf);
    intf->driver = NULL;
    usb_set_intfdata(intf, NULL);
}

/* The parent is the hub it's connected to, NULL for the root hub */
struct usb_device* usb_alloc_dev(struct usb_device* parent) {
    struct usb_device* dev = calloc(1, sizeof(*dev));

    if (!dev) {
        return NULL;
    }

    dev->state = USB_STATE_ATTACHED;
    if (!parent) {
        dev->devpath[0] = '0';
    }
    dev->parent = parent;
    INIT_LIST_HEAD(&dev->urb_list);
    list_add(&dev->dev_list, &usb_hcd.dev_list);

    return dev;
}

/* Its endpoints have to be disabled first, so that no transfer uses it anymore */
void usb_free_dev(struct usb_device* dev) {
    list_del(&dev->dev_list);
    usb_free_configurations(dev);
    free(dev);
}

/* Returns 0 if they are all in use. That's the address of a device that doesn't have one yet. */
static int find_free_address(int first) {
    for (int address = first; address <= MAX_ADDRESS; address++) {
        if (!usb_hcd.is_address_used[address]) {
            return address;
        }
    }
    return 0;
}

/* The device only gets to know it with usb_set_address() */
void usb_choose_address(struct usb_device* dev) {
    /* Not the one of a device that was just unplugged */
    int address = find_free_address(usb_hcd.next_address);

    if (address == 0) {
        address = find_free_address(1);
    }

    dev->devnum                      = address;
    usb_hcd.is_address_used[address] = true;
    usb_hcd.next_address             = address < MAX_ADDRESS ? address + 1 : 1;
}

static void release_address(struct usb_device* dev) {
    if (dev->devnum > 0) {
        usb_hcd.is_address_used[dev->devnum] = false;
    }
    dev->devnum = -1;
}

/**
 * usb_disconnect - gets rid of a device, and of everything connected to it
 * @pdev: where the pointer to the device is, it's set to NULL
 *
 * Only for the hub driver and the root hub. This waits, so completion functions
 * may not call it.
 */
void usb_disconnect(struct usb_device** pdev) {
    struct usb_device* dev = *pdev;

    if (!dev) {
        return;
    }

    usbprintk("address %d\n", dev->devnum);
    *pdev      = NULL;

    /* New transfers fail from now on */
    dev->state = USB_STATE_NOTATTACHED;

    for (int i = 0; i < USB_MAXCHILDREN; i++) {
        usb_disconnect(&dev->children[i]);
    }

    if (dev->actconfig) {
        for (int i = 0; i < dev->actconfig->desc.bNumInterfaces; i++) {
            usb_unbind_interface(&dev->actconfig->interface[i]);
        }
    }

    for (int i = 0; i < 16; i++) {
        usb_hcd_endpoint_disable(dev, i);
        usb_hcd_endpoint_disable(dev, USB_DIR_IN | i);
    }

    release_address(dev);
    usb_free_dev(dev);
}

// used for new devices, and by the hub driver to reset a device
int usb_set_address(struct usb_device* dev) {
    int retval;

    if (dev->devnum == 0) {
        return -EINVAL;
    }
    if (dev->state != USB_STATE_DEFAULT && dev->state != USB_STATE_ADDRESS) {
        return -EINVAL;
    }
    retval = usb_control_msg(dev, usb_snddefctrl(dev), USB_REQ_SET_ADDRESS,
                             0, dev->devnum, 0, NULL, 0, USB_CTRL_SET_TIMEOUT);
    if (retval == 0) {
        dev->state = USB_STATE_ADDRESS;
    }
    return retval;
}

/* Gets a string without the spaces some devices add at the end of it. It's empty if there's nothing left. */
static void get_trimmed_string(struct usb_device* dev, int index, char* buf, size_t size) {
    int length = index ? usb_string(dev, index, buf, size) : 0;

    while (length > 0 && buf[length - 1] == ' ') {
        length--;
    }
    buf[length > 0 ? length : 0] = 0;
}

/* Gives the device a name to show, "Product (Maker)" if it has both strings */
static void set_device_name(struct usb_device* dev) {
    char  unnamed[30];
    char* product;
    char* maker;

    sprintf(unnamed, "USB device %04x:%04x", dev->descriptor.idVendor, dev->descriptor.idProduct);
    strcpy(dev->name, unnamed);

    product = malloc(2 * STRING_SIZE);
    if (!product) {
        return;
    }
    maker = product + STRING_SIZE;

    get_trimmed_string(dev, dev->descriptor.iProduct, product, STRING_SIZE);
    get_trimmed_string(dev, dev->descriptor.iManufacturer, maker, STRING_SIZE);
    if (product[0] == 0) {
        strcpy(product, unnamed);
    }
    if (maker[0] != 0) {
        snprintf(dev->name, sizeof(dev->name), "%s (%s)", product, maker);
    } else {
        snprintf(dev->name, sizeof(dev->name), "%s", product);
    }
    free(product);
}

static void set_control_packet_size(struct usb_device* dev, int size) {
    dev->max_packet[0][0] = size;
    dev->max_packet[1][0] = size;
}

/* Tells the device its address, and finds out how large the packets of endpoint 0 can be */
static int usb_assign_address(struct usb_device* dev) {
    int result = 0;

    /* Every device can do that much */
    set_control_packet_size(dev, 8);

    for (int tries = 0; tries < 2; tries++) {
        result = usb_set_address(dev);
        if (result < 0) {
            usb_wait(200, NULL);
            result = usb_set_address(dev);
        }
        if (result < 0) {
            usb_wait(200, NULL);
            usbprintk("USB device not accepting new address=%d (error=%d)\n", dev->devnum, result);
            dev->state = USB_STATE_DEFAULT;
            return result;
        }

        usb_wait(10, NULL); /* Let the SET_ADDRESS settle */

        /* The size of the packets is in the first 8 bytes */
        result = usb_get_descriptor(dev, USB_DT_DEVICE, 0, &dev->descriptor, 8);
        if (result >= 8) {
            if (dev->speed == USB_SPEED_FULL) { /* It's always 8 for the slow ones */
                set_control_packet_size(dev, dev->descriptor.bMaxPacketSize0);
            }
            return 0;
        }
        usb_wait(100, NULL);
    }

    usbprintk("can't read the start of the device descriptor (%d)\n", result);
    return result < 0 ? result : -EIO;
}

/* Everything until the device can be used */
static int usb_configure_device(struct usb_device* dev) {
    int result = usb_assign_address(dev);

    if (result < 0) {
        return result;
    }

    result = usb_get_descriptor(dev, USB_DT_DEVICE, 0, &dev->descriptor, sizeof(dev->descriptor));
    if (result < (int)sizeof(dev->descriptor)) {
        usbprintk("can't read the device descriptor (%d)\n", result);
        return result < 0 ? result : -EIO;
    }

    result = usb_read_configurations(dev);
    if (result < 0) {
        return result;
    }

    return usb_set_configuration(dev, dev->config[0].desc.bConfigurationValue);
}

/**
 * usb_new_device - sets up a device that was reset, and looks for its drivers
 *
 * Only for the hub driver and the root hub. This waits, so completion functions
 * may not call it. Returns 0, or a negative error number.
 */
int usb_new_device(struct usb_device* dev) {
    const int result = usb_configure_device(dev);

    if (result < 0) {
        usbprintk("can't set up device %d (%d)\n", dev->devnum, result);
        release_address(dev);
        return result;
    }

    set_device_name(dev);
    usb_show_device(dev);

    /* Interfaces get bound to drivers, not devices. */
    for (int i = 0; i < dev->actconfig->desc.bNumInterfaces; i++) {
        struct usb_interface* interface = &dev->actconfig->interface[i];

        interface->usb_dev              = dev;
        usb_bind_interface(interface);
    }
    return 0;
}

void usb_init(void) {
    usb_driver_count = 0;
    usb_hub_init();
}
