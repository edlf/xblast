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

#include "linux/usb.h"
#include "hcd.h"


extern int usb_hub_init(void);


#define MAX_DRIVERS 8
static struct usb_driver *usb_drivers[MAX_DRIVERS];
static int                usb_driver_count;

/**
 * usb_register - register a USB driver
 * @new_driver: USB operations for the driver
 *
 * Registers a USB driver with the USB core. It's offered every interface found
 * from now on, after the drivers registered before it.
 * Returns a negative error code on failure and 0 on success.
 */
int                       usb_register(struct usb_driver *new_driver) {
    if (usb_driver_count >= MAX_DRIVERS) {
        usbprintk("too many drivers for %s\n", new_driver->name);
        return -ENOMEM;
    }

    usbprintk("driver %i: %s\n", usb_driver_count, new_driver->name);
    usb_drivers[usb_driver_count++] = new_driver;
    return 0;
}

/**
 * usb_ifnum_to_if - get the interface object with a given interface number (usbcore-internal)
 * @dev: the device whose current configuration is considered
 * @ifnum: the desired interface
 *
 * This walks the device descriptor for the currently active configuration
 * and returns a pointer to the interface with that particular interface
 * number, or null.
 *
 * Note that configuration descriptors are not required to assign interface
 * numbers sequentially, so that it would be incorrect to assume that
 * the first interface in that descriptor corresponds to interface zero.
 * This routine helps device drivers avoid such mistakes.
 * However, you should make sure that you do the right thing with any
 * alternate settings available for this interfaces.
 */
struct usb_interface *usb_ifnum_to_if(struct usb_device *dev, unsigned ifnum) {
    int i;

    for (i = 0; i < dev->actconfig->desc.bNumInterfaces; i++)
        if (dev->actconfig->interface[i].altsetting[0].desc.bInterfaceNumber == ifnum)
            return &dev->actconfig->interface[i];

    return NULL;
}

/**
 * usb_match_id - find first usb_device_id matching device or interface
 * @interface: the interface of interest
 * @id: array of usb_device_id structures, terminated by zero entry
 *
 * usb_match_id searches an array of usb_device_id's and returns
 * the first one matching the device or interface, or null.
 *
 * The "match_flags" element in a usb_device_id controls which members are
 * used. If the corresponding bit is set, the value in the device_id must match
 * its corresponding member in the device or interface descriptor, or else the
 * device_id does not match. The macros USB_DEVICE and USB_INTERFACE_INFO set it.
 */
static const struct usb_device_id *
usb_match_id(struct usb_interface *interface, const struct usb_device_id *id) {
    struct usb_host_interface *intf;
    struct usb_device         *dev;

    if (id == NULL) {
        usbprintk("NULL id...\n");
        return NULL;
    }

    intf = &interface->altsetting[interface->act_altsetting];
    dev  = interface_to_usbdev(interface);

    usbprintk("Checking USB named \"%s\": Vendor:0x%04X  Product:0x%04X  Class:0x%02X\n", dev->name, dev->descriptor.idVendor, dev->descriptor.idProduct, dev->descriptor.bDeviceClass);
    for (; id->idVendor || id->bDeviceClass || id->bInterfaceClass; id++) {
        if ((id->match_flags & USB_DEVICE_ID_MATCH_VENDOR) &&
            id->idVendor != dev->descriptor.idVendor) {
            continue;
        }

        if ((id->match_flags & USB_DEVICE_ID_MATCH_PRODUCT) &&
            id->idProduct != dev->descriptor.idProduct) {
            continue;
        }

        if ((id->match_flags & USB_DEVICE_ID_MATCH_DEV_CLASS) &&
            (id->bDeviceClass != dev->descriptor.bDeviceClass))
            continue;

        if ((id->match_flags & USB_DEVICE_ID_MATCH_INT_CLASS) &&
            (id->bInterfaceClass != intf->desc.bInterfaceClass))
            continue;

        if ((id->match_flags & USB_DEVICE_ID_MATCH_INT_SUBCLASS) &&
            (id->bInterfaceSubClass != intf->desc.bInterfaceSubClass))
            continue;

        if ((id->match_flags & USB_DEVICE_ID_MATCH_INT_PROTOCOL) &&
            (id->bInterfaceProtocol != intf->desc.bInterfaceProtocol))
            continue;
        usbprintk("Proper USB device found. Name : %s\n", dev->name);
        return id;
    }
    usbprintk("USB named \"%s\" not found... Vendor:0x%04X  Product:0x%04X\n", dev->name, dev->descriptor.idVendor, dev->descriptor.idProduct);

    return NULL;
}

/* Looks for a driver. The first one to accept the interface owns it. Offering it
 * to others afterwards would let them overwrite the private data of the owner. */
static void usb_bind_interface(struct usb_interface *intf) {
    for (int i = 0; i < usb_driver_count; i++) {
        struct usb_driver          *driver = usb_drivers[i];
        const struct usb_device_id *id     = usb_match_id(intf, driver->id_table);

        if (id && driver->probe(intf, id) == 0) {
            intf->driver = driver;
            return;
        }
    }
    usbprintk("No driver...\n");
}

static void usb_unbind_interface(struct usb_interface *intf) {
    if (!intf->driver)
        return;

    intf->driver->disconnect(intf);
    intf->driver = NULL;
    usb_set_intfdata(intf, NULL);
}

/**
 * usb_alloc_dev - allocate a usb device structure (usbcore-internal)
 * @parent: hub to which device is connected
 * @bus: bus used to access the device
 *
 * Only hub drivers (including virtual root hub drivers for host
 * controllers) should ever call this.
 *
 * This waits, so completion functions may not call it.
 */
struct usb_device *usb_alloc_dev(struct usb_device *parent, struct usb_bus *bus) {
    struct usb_device *dev;

    dev = malloc(sizeof(*dev));
    if (!dev)
        return NULL;

    memset(dev, 0, sizeof(*dev));

    dev->refcount = 1;
    dev->state    = USB_STATE_ATTACHED;

    usb_bus_get(bus);

    if (!parent)
        dev->devpath[0] = '0';
    dev->bus    = bus;
    dev->parent = parent;

    if (dev->bus->op->allocate)
        dev->bus->op->allocate(dev);

    return dev;
}

/**
 * usb_get_dev - increments the reference count of the usb device structure
 * @dev: the device being referenced
 *
 * Each live reference to a device should be refcounted.
 *
 * A pointer to the device with the incremented reference counter is returned.
 */
struct usb_device *usb_get_dev(struct usb_device *dev) {
    if (dev)
        dev->refcount++;
    return dev;
}

/**
 * usb_put_dev - release a use of the usb device structure
 * @dev: device that's been disconnected
 *
 * Must be called when a user of a device is finished with it.  When the last
 * user of the device calls this function, the memory of the device is freed.
 */
void usb_put_dev(struct usb_device *dev) {
    if (!dev || --dev->refcount != 0)
        return;

    if (dev->bus->op->deallocate)
        dev->bus->op->deallocate(dev);
    usb_destroy_configuration(dev);
    usb_bus_put(dev->bus);
    free(dev);
}


/**
 * usb_disconnect - disconnect a device (usbcore-internal)
 * @pdev: pointer to device being disconnected
 *
 * Something got disconnected. Get rid of it, and all of its children.
 *
 * Only hub drivers (including virtual root hub drivers for host
 * controllers) should ever call this.
 *
 * This waits, so completion functions may not call it.
 */
void usb_disconnect(struct usb_device **pdev) {
    struct usb_device     *dev = *pdev;
    struct usb_bus        *bus;
    struct usb_operations *ops;
    int                    i;

    if (!dev) {
        usbprintk("%s nodev\n", __FUNCTION__);
        return;
    }
    bus = dev->bus;
    if (!bus) {
        usbprintk("%s nobus\n", __FUNCTION__);
        return;
    }
    ops        = bus->op;

    *pdev      = NULL;

    /* mark the device as inactive, so any further urb submissions for
     * this device will fail.
     */
    dev->state = USB_STATE_NOTATTACHED;

    usbprintk("USB disconnect, address %d\n", dev->devnum);

    /* Free up all the children before we remove this device */
    for (i = 0; i < USB_MAXCHILDREN; i++) {
        struct usb_device **child = dev->children + i;
        if (*child)
            usb_disconnect(child);
    }

    /* disconnect() drivers from interfaces (a key side effect) */
    usbprintk("unregistering interfaces\n");
    if (dev->actconfig) {
        for (i = 0; i < dev->actconfig->desc.bNumInterfaces; i++)
            usb_unbind_interface(&dev->actconfig->interface[i]);
    }

    /* deallocate hcd/hardware state */
    if (ops->disable) {
        void (*disable)(struct usb_device *, int) = ops->disable;

        for (i = 0; i < 15; i++) {
            disable(dev, i);
            disable(dev, USB_DIR_IN | i);
        }
    }

    usbprintk("unregistering device\n");
    /* Free the device number */
    if (dev->devnum > 0) {
        clear_bit(dev->devnum, dev->bus->devmap.devicemap);
    }
    usb_put_dev(dev); /* taken by usb_new_device() */

    /* Decrement the reference count, it'll auto free everything when */
    /* it hits 0 which could very well be now */
    usb_put_dev(dev);
}

/**
 * usb_connect - pick device address (usbcore-internal)
 * @dev: newly detected device (in DEFAULT state)
 *
 * Picks a device address.  It's up to the hub (or root hub) driver
 * to handle and manage enumeration, starting from the DEFAULT state.
 * Only hub drivers (including virtual root hub drivers for host
 * controllers) should ever call this.
 */
void usb_connect(struct usb_device *dev) {
    int devnum;

    dev->descriptor.bMaxPacketSize0 = 8; /* Start off at 8 bytes  */

    /* Try to allocate the next devnum beginning at bus->devnum_next. */
    devnum                          = find_next_zero_bit(dev->bus->devmap.devicemap, 128, dev->bus->devnum_next);
    if (devnum >= 128)
        devnum = find_next_zero_bit(dev->bus->devmap.devicemap, 128, 1);

    dev->bus->devnum_next = (devnum >= 127 ? 1 : devnum + 1);

    if (devnum < 128) {
        set_bit(devnum, dev->bus->devmap.devicemap);
        dev->devnum = devnum;
    }
}


// hub-only!! ... and only exported for reset/reinit path.
// otherwise used internally, for usb_new_device()
int usb_set_address(struct usb_device *dev) {
    int retval;

    if (dev->devnum == 0)
        return -EINVAL;
    if (dev->state != USB_STATE_DEFAULT && dev->state != USB_STATE_ADDRESS)
        return -EINVAL;
    retval = usb_control_msg(dev, usb_snddefctrl(dev), USB_REQ_SET_ADDRESS,
                             0, dev->devnum, 0, NULL, 0, USB_CTRL_SET_TIMEOUT);
    if (retval == 0)
        dev->state = USB_STATE_ADDRESS;
    return retval;
}


/* Gets a string without the spaces some devices add at the end of it. Returns
 * false if there's nothing left. */
static bool get_trimmed_string(struct usb_device *dev, int index, char *buf, size_t size) {
    int length = index ? usb_string(dev, index, buf, size) : 0;

    while (length > 0 && buf[length - 1] == ' ')
        buf[--length] = 0;
    return length > 0;
}

/* improve on the default device description, if we can ... and
 * while we're at it, maybe show the vendor and product strings.
 */
static void set_device_description(struct usb_device *dev) {
    void *buf;
    int   mfgr       = dev->descriptor.iManufacturer;
    int   prod       = dev->descriptor.iProduct;
    int   vendor_id  = dev->descriptor.idVendor;
    int   product_id = dev->descriptor.idProduct;
    char *mfgr_str, *prod_str;

    /* set default; keep it if there are no strings, or malloc fails */
    sprintf(dev->name, "USB device %04x:%04x",
            vendor_id, product_id);

    if (!(buf = malloc(256 * 2)))
        return;

    prod_str = (char *)buf;
    mfgr_str = (char *)buf + 256;

    if (get_trimmed_string(dev, prod, prod_str, 256)) {
#ifdef DEBUG
        usbprintk("Product: %s\n", prod_str);
#endif
    } else {
        prod_str = 0;
    }

    if (get_trimmed_string(dev, mfgr, mfgr_str, 256)) {
#ifdef DEBUG
        usbprintk("Manufacturer: %s\n", mfgr_str);
#endif
    } else {
        mfgr_str = 0;
    }

    /* describe as either:
     * - both strings:   'product descr (vendor descr)'
     * - product only:   'product descr'
     * - vendor only:    'USB device vvvv:pppp (vendor descr)'
     * - neither string: 'USB device vvvv:pppp'
     */

    if (prod_str && mfgr_str) {

        snprintf(dev->name, sizeof dev->name,
                 "%s (%s)", prod_str, mfgr_str);
    } else if (prod_str) {
        snprintf(dev->name, sizeof dev->name, "%s", prod_str);
    } else if (mfgr_str) {
        snprintf(dev->name, sizeof dev->name,
                 "USB device %04x:%04x (%s)",
                 vendor_id, product_id, mfgr_str);
    }
    free(buf);
}

/*
 * By the time we get here, we chose a new device address
 * and is in the default state. We need to identify the thing and
 * get the ball rolling..
 *
 * Returns 0 for success, != 0 for error.
 *
 * This waits, so completion functions may not call it.
 *
 * Only hub drivers (including virtual root hub drivers for host
 * controllers) should ever call this.
 */
#define NEW_DEVICE_RETRYS  2
#define SET_ADDRESS_RETRYS 2
int usb_new_device(struct usb_device *dev) {
    int err = 0;
    int i;
    int j;

    /* USB 2.0 section 5.5.3 talks about ep0 maxpacket ...
     * it's fixed size except for full speed devices.
     */
    switch (dev->speed) {
    case USB_SPEED_FULL: /* 8, 16, 32, or 64 */
        /* to determine the ep0 maxpacket size, read the first 8
         * bytes from the device descriptor to get bMaxPacketSize0;
         * then correct our initial (small) guess.
         */
        // FALLTHROUGH
    case USB_SPEED_LOW: /* fixed at 8 */
        i = 8;
        break;
    default:
        return -EINVAL;
    }
    dev->epmaxpacketin[0]  = i;
    dev->epmaxpacketout[0] = i;

    for (i = 0; i < NEW_DEVICE_RETRYS; ++i) {

        for (j = 0; j < SET_ADDRESS_RETRYS; ++j) {
            err = usb_set_address(dev);
            if (err >= 0)
                break;
            wait_ms_blocking(200);
        }
        if (err < 0) {
            usbprintk("USB device not accepting new address=%d (error=%d)\n", dev->devnum, err);
            dev->state = USB_STATE_DEFAULT;
            clear_bit(dev->devnum, dev->bus->devmap.devicemap);
            dev->devnum = -1;
            return 1;
        }

        wait_ms_blocking(10); /* Let the SET_ADDRESS settle */

        /* high and low speed devices don't need this... */
        err = usb_get_descriptor(dev, USB_DT_DEVICE, 0, &dev->descriptor, 8);
        if (err >= 8)
            break;
        wait_ms_blocking(100);
    }

    if (err < 8) {
        if (err < 0)
            usbprintk("USB device not responding, giving up (error=%d)\n", err);
        else
            usbprintk("USB device descriptor short read (expected %i, got %i)\n", 8, err);
        clear_bit(dev->devnum, dev->bus->devmap.devicemap);
        dev->devnum = -1;
        return 1;
    }
    if (dev->speed == USB_SPEED_FULL) {
        dev->epmaxpacketin[0]  = dev->descriptor.bMaxPacketSize0;
        dev->epmaxpacketout[0] = dev->descriptor.bMaxPacketSize0;
    }

    /* USB device state == addressed ... still not usable */

    err = usb_get_device_descriptor(dev);
    if (err < (signed)sizeof(dev->descriptor)) {
        if (err < 0)
            usbprintk("unable to get device descriptor (error=%d)\n", err);
        else
            usbprintk("USB device descriptor short read (expected %Zi, got %i)\n", sizeof(dev->descriptor), err);

        clear_bit(dev->devnum, dev->bus->devmap.devicemap);
        dev->devnum = -1;
        return 1;
    }

    err = usb_get_configuration(dev);
    if (err < 0) {
        usbprintk("unable to get device %d configuration (error=%d)\n", dev->devnum, err);
        clear_bit(dev->devnum, dev->bus->devmap.devicemap);
        dev->devnum = -1;
        return 1;
    }

    /* we set the default configuration here */
    err = usb_set_configuration(dev, dev->config[0].desc.bConfigurationValue);
    if (err) {
        usbprintk("failed to set device %d default configuration (error=%d)\n", dev->devnum, err);
        clear_bit(dev->devnum, dev->bus->devmap.devicemap);
        dev->devnum = -1;
        return 1;
    }

    /* USB device state == configured ... tell the world! */

    usbprintk("new device strings: Mfr=%d, Product=%d, SerialNumber=%d\n", dev->descriptor.iManufacturer, dev->descriptor.iProduct, dev->descriptor.iSerialNumber);
    set_device_description(dev);

#ifdef DEBUG
    if (dev->descriptor.iSerialNumber)
        usb_show_string(dev, "SerialNumber", dev->descriptor.iSerialNumber);
#endif
    usb_get_dev(dev); /* released by usb_disconnect() */

    /* Interfaces get bound to drivers, not devices. */
    for (i = 0; i < dev->actconfig->desc.bNumInterfaces; i++) {
        struct usb_interface *interface = &dev->actconfig->interface[i];

        interface->usb_dev              = dev;
        usbprintk("%s-%s: interface %d\n", dev->bus->bus_name, dev->devpath,
                  interface->altsetting[interface->act_altsetting].desc.bInterfaceNumber);
        usb_bind_interface(interface);
    }

    usb_show_device(dev);

    return 0;
}

/**
 * usb_buffer_alloc - allocate dma-consistent buffer for URB_NO_DMA_MAP
 * @dev: device the buffer will be used with
 * @size: requested buffer size
 * @dma: used to return DMA address of buffer
 *
 * Return value is either null (indicating no buffer could be allocated), or
 * the cpu-space pointer to a buffer that may be used to perform DMA to the
 * specified device.  Such cpu-space buffers are returned along with the DMA
 * address (through the pointer provided).
 *
 * These buffers are used with URB_NO_DMA_MAP set in urb->transfer_flags to
 * avoid behaviors like using "DMA bounce buffers", or tying down I/O mapping
 * hardware for long idle periods.  The implementation varies between
 * platforms, depending on details of how DMA will work to this device.
 * Using these buffers also helps prevent cacheline sharing problems on
 * architectures where CPU caches are not DMA-coherent.
 *
 * When the buffer is no longer used, free it with usb_buffer_free().
 */
void *usb_buffer_alloc(
    struct usb_device *dev,
    size_t             size,
    uint32_t          *dma) {
    if (!dev || !dev->bus || !dev->bus->op || !dev->bus->op->buffer_alloc)
        return 0;
    return dev->bus->op->buffer_alloc(dev->bus, size, dma);
}

/**
 * usb_buffer_free - free memory allocated with usb_buffer_alloc()
 * @dev: device the buffer was used with
 * @size: requested buffer size
 * @addr: CPU address of buffer
 * @dma: DMA address of buffer
 *
 * This reclaims an I/O buffer, letting it be reused.  The memory must have
 * been allocated using usb_buffer_alloc(), and the parameters must match
 * those provided in that allocation request.
 */
void usb_buffer_free(
    struct usb_device *dev,
    size_t             size,
    void              *addr,
    uint32_t           dma) {
    if (!dev || !dev->bus || !dev->bus->op || !dev->bus->op->buffer_free)
        return;
    dev->bus->op->buffer_free(dev->bus, size, addr, dma);
}

/*
 * Init
 */
int usb_init(void) {
    usb_driver_count = 0;
    return usb_hub_init();
}
