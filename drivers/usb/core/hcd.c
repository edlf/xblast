/*
 * (C) Copyright Linus Torvalds 1999
 * (C) Copyright Johannes Erdfelt 1999-2001
 * (C) Copyright Andreas Gal 1999
 * (C) Copyright Gregory P. Smith 1999
 * (C) Copyright Deti Fliegl 1999
 * (C) Copyright Randy Dunlap 2000
 * (C) Copyright David Brownell 2000-2002
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the
 * Free Software Foundation; either version 2 of the License, or (at your
 * option) any later version.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY
 * or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU General Public License
 * for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software Foundation,
 * Inc., 675 Mass Ave, Cambridge, MA 02139, USA.
 */

#include "linux/usb.h"
#include "string.h"

#include "hcd.h"


/*
 * USB Host Controller Driver framework
 *
 * Plugs into usbcore (usb_bus) and lets HCDs share code, minimizing
 * HCD-specific behaviors/bugs.
 *
 * This does error checks, tracks devices and urbs, and delegates to a
 * "hc_driver" only for code (and data) that really needs to know about
 * hardware differences.  That includes root hub registers, i/o queues,
 * and so on ... but as little else as possible.
 *
 * Shared code includes most of the "root hub" code (these are emulated,
 * though each HC's hardware works differently), starting and stopping, plus
 * request tracking overhead.
 *
 * Happens the USB 2.0 spec says this would be invisible inside the "USBD",
 * and includes mostly a "HCDI" (HCD Interface) along with some APIs used
 * only by the hub driver ... and that neither should be seen or used by
 * usb client device drivers.
 *
 * Contributors of ideas or unattributed patches include: David Brownell,
 * Roman Weissgaerber, Rory Bolt, Greg Kroah-Hartman, ...
 */


/* the one that usb_poll() looks after, NULL if there's none */
static struct usb_hcd *running_hcd;

/* used when allocating bus numbers */
#define USB_MAXBUS 64
struct usb_busmap {
    unsigned long busmap[USB_MAXBUS / (8 * sizeof(unsigned long))];
};
static struct usb_busmap   busmap;

/*
 * Sharable chunks of root hub code.
 */


/* no usb 2.0 root hub "device qualifier" descriptor: one speed only */

/* usb 1.1 root hub device descriptor */
static const unsigned char usb11_rh_dev_descriptor[18] = {
    0x12,       /*  uint8_t  bLength; */
    0x01,       /*  uint8_t  bDescriptorType; Device */
    0x10, 0x01, /*  uint16_t bcdUSB; v1.1 */

    0x09, /*  uint8_t  bDeviceClass; HUB_CLASSCODE */
    0x00, /*  uint8_t  bDeviceSubClass; */
    0x00, /*  uint8_t  bDeviceProtocol; [ low/full speeds only ] */
    0x08, /*  uint8_t  bMaxPacketSize0; 8 Bytes */

    0x00, 0x00, /*  uint16_t idVendor; */
    0x00, 0x00, /*  uint16_t idProduct; */
    0x05, 0x02, /*  uint16_t bcdDevice */

    0x03, /*  uint8_t  iManufacturer; */
    0x02, /*  uint8_t  iProduct; */
    0x01, /*  uint8_t  iSerialNumber; */
    0x01  /*  uint8_t  bNumConfigurations; */
};


/* Configuration descriptors for our root hubs */

static const unsigned char fs_rh_config_descriptor[] = {

    /* one configuration */
    0x09,       /*  uint8_t  bLength; */
    0x02,       /*  uint8_t  bDescriptorType; Configuration */
    0x19, 0x00, /*  uint16_t wTotalLength; */
    0x01,       /*  uint8_t  bNumInterfaces; (1) */
    0x01,       /*  uint8_t  bConfigurationValue; */
    0x00,       /*  uint8_t  iConfiguration; */
    0x40,       /*  uint8_t  bmAttributes;
                 Bit 7: Bus-powered,
                     6: Self-powered,
                     5 Remote-wakwup,
                     4..0: resvd */
    0x00,       /*  uint8_t  MaxPower; */

    /* USB 1.1:
     * USB 2.0, single TT organization (mandatory):
     *    one interface, protocol 0
     *
     * USB 2.0, multiple TT organization (optional):
     *    two interfaces, protocols 1 (like single TT)
     *    and 2 (multiple TT mode) ... config is
     *    sometimes settable
     *    NOT IMPLEMENTED
     */

    /* one interface */
    0x09, /*  uint8_t  if_bLength; */
    0x04, /*  uint8_t  if_bDescriptorType; Interface */
    0x00, /*  uint8_t  if_bInterfaceNumber; */
    0x00, /*  uint8_t  if_bAlternateSetting; */
    0x01, /*  uint8_t  if_bNumEndpoints; */
    0x09, /*  uint8_t  if_bInterfaceClass; HUB_CLASSCODE */
    0x00, /*  uint8_t  if_bInterfaceSubClass; */
    0x00, /*  uint8_t  if_bInterfaceProtocol; [usb1.1 or single tt] */
    0x00, /*  uint8_t  if_iInterface; */

    /* one endpoint (status change endpoint) */
    0x07,       /*  uint8_t  ep_bLength; */
    0x05,       /*  uint8_t  ep_bDescriptorType; Endpoint */
    0x81,       /*  uint8_t  ep_bEndpointAddress; IN Endpoint 1 */
    0x03,       /*  uint8_t  ep_bmAttributes; Interrupt */
    0x02, 0x00, /*  uint16_t ep_wMaxPacketSize; 1 + (MAX_ROOT_PORTS / 8) */
    0xff        /*  uint8_t  ep_bInterval; (255ms -- usb 2.0 spec) */
};

/*
 * helper routine for returning string descriptors in UTF-16LE
 * input can actually be ISO-8859-1; ASCII is its 7-bit subset
 */
static int ascii2utf(char *s, unsigned char *utf, int utfmax) {
    int retval;

    for (retval = 0; *s && utfmax > 1; utfmax -= 2, retval += 2) {
        *utf++ = *s++;
        *utf++ = 0;
    }
    return retval;
}

/*
 * rh_string - provides manufacturer, product and serial strings for root hub
 * @id: the string ID number (1: serial number, 2: product, 3: vendor)
 * @hcd: the host controller for this root hub
 * @type: string describing our driver
 * @data: return packet in UTF-16 LE
 * @len: length of the return packet
 *
 * Produces either a manufacturer, product or serial number string for the
 * virtual root hub device.
 */
static int rh_string(
    int             id,
    struct usb_hcd *hcd,
    unsigned char  *data,
    int             len) {
    char buf[100];

    // language ids
    if (id == 0) {
        *data++ = 4;
        *data++ = 3; /* 4 bytes string data */
        *data++ = 0x09;
        *data++ = 0x04; /* MSFT-speak for "en-us" */
        return 4;

        // serial number
    } else if (id == 1) {
        strcpy(buf, hcd->self.bus_name);

        // product description
    } else if (id == 2) {
        strcpy(buf, hcd->product_desc);

        // id 3 == vendor description
    } else if (id == 3) {
        sprintf(buf, "XBOX ---- %s", hcd->description);

        // unsupported IDs --> "protocol stall"
    } else
        return 0;

    data[0] = 2 * (strlen(buf) + 1);
    data[1] = 3; /* type == string */
    return 2 + ascii2utf(buf, data + 2, len - 2);
}


/* Root hub control transfers execute synchronously */
static int rh_call_control(struct usb_hcd *hcd, struct urb *urb) {
    struct usb_ctrlrequest *cmd = (struct usb_ctrlrequest *)urb->setup_packet;
    unsigned short          typeReq, wValue, wIndex, wLength;
    const unsigned char    *bufp = 0;
    unsigned char          *ubuf = urb->transfer_buffer;
    int                     len  = 0;

    typeReq                      = (cmd->bRequestType << 8) | cmd->bRequest;
    wValue                       = cmd->wValue;
    wIndex                       = cmd->wIndex;
    wLength                      = cmd->wLength;

    if (wLength > urb->transfer_buffer_length)
        goto error;

    /* set up for success */
    urb->status        = 0;
    urb->actual_length = wLength;
    switch (typeReq) {

        /* DEVICE REQUESTS */

    case DeviceRequest | USB_REQ_GET_STATUS:
        // DEVICE_REMOTE_WAKEUP
        ubuf[0] = 1; // selfpowered
        ubuf[1] = 0;
        /* FALLTHROUGH */
    case DeviceOutRequest | USB_REQ_CLEAR_FEATURE:
    case DeviceOutRequest | USB_REQ_SET_FEATURE:
        usbprintk("no device features yet yet\n");
        break;
    case DeviceRequest | USB_REQ_GET_CONFIGURATION:
        ubuf[0] = 1;
        /* FALLTHROUGH */
    case DeviceOutRequest | USB_REQ_SET_CONFIGURATION:
        break;
    case DeviceRequest | USB_REQ_GET_DESCRIPTOR:
        switch (wValue & 0xff00) {
        case USB_DT_DEVICE << 8:
            bufp = usb11_rh_dev_descriptor;
            len  = 18;
            break;
        case USB_DT_CONFIG << 8:
            bufp = fs_rh_config_descriptor;
            len  = sizeof fs_rh_config_descriptor;
            break;
        case USB_DT_STRING << 8:
            urb->actual_length = rh_string(
                wValue & 0xff, hcd,
                ubuf, wLength);
            break;
        default:
            goto error;
        }
        break;
    case DeviceRequest | USB_REQ_GET_INTERFACE:
        ubuf[0] = 0;
        /* FALLTHROUGH */
    case DeviceOutRequest | USB_REQ_SET_INTERFACE:
        break;
    case DeviceOutRequest | USB_REQ_SET_ADDRESS:
        // wValue == urb->dev->devaddr
        usbprintk("root hub device address %d\n", wValue);
        break;

        /* INTERFACE REQUESTS (no defined feature/status flags) */

        /* ENDPOINT REQUESTS */

    case EndpointRequest | USB_REQ_GET_STATUS:
        // ENDPOINT_HALT flag
        ubuf[0] = 0;
        ubuf[1] = 0;
        /* FALLTHROUGH */
    case EndpointOutRequest | USB_REQ_CLEAR_FEATURE:
    case EndpointOutRequest | USB_REQ_SET_FEATURE:
        usbprintk("no endpoint features yet\n");
        break;

        /* CLASS REQUESTS (and errors) */

    default:
        /* non-generic request */
        urb->status = hcd->driver->hub_control(hcd,
                                               typeReq, wValue, wIndex,
                                               ubuf, wLength);
        break;
    error:
        /* "protocol stall" on error */
        urb->status = -EPIPE;
        usbprintk("unsupported hub control message (maxchild %d)\n", urb->dev->maxchild);
    }
    if (urb->status) {
        urb->actual_length = 0;
        usbprintk("CTRL: TypeReq=0x%x val=0x%x idx=0x%x len=%d ==> %d\n", typeReq, wValue, wIndex, wLength, urb->status);
    }
    if (bufp) {
        if (urb->transfer_buffer_length < len)
            len = urb->transfer_buffer_length;
        urb->actual_length = len;
        // always USB_DIR_IN, toward host
        memcpy(ubuf, bufp, len);
    }

    /* any errors get returned through the urb completion */
    usb_hcd_giveback_urb(hcd, urb);
    return 0;
}


/*
 * There is no interrupt for the root hub, so usb_poll() looks at it instead.
 */

static int rh_status_urb(struct usb_hcd *hcd, struct urb *urb) {
    int len = 1 + (urb->dev->maxchild / 8);

    if (hcd->rh_urb || urb->status != -EINPROGRESS || urb->transfer_buffer_length < len) {
        usbprintk("not queuing rh status urb, stat %d\n", urb->status);
        return -EINVAL;
    }

    hcd->rh_urb = urb;
    urb->hcpriv = hcd; /* nonzero to indicate it's queued */
    return 0;
}

static void rh_report_status(struct usb_hcd *hcd) {
    struct urb *urb = hcd->rh_urb;
    int         length;

    /* do nothing if the hc is gone or the urb's been unlinked */
    if (!urb || urb->status != -EINPROGRESS || !HCD_IS_RUNNING(hcd->state))
        return;

    length = hcd->driver->hub_status_data(hcd, urb->transfer_buffer);
    if (length > 0) {
        hcd->rh_urb        = NULL;
        urb->actual_length = length;
        urb->status        = 0;
        urb->hcpriv        = 0;
        usb_hcd_giveback_urb(hcd, urb);
    }
}


static int rh_urb_enqueue(struct usb_hcd *hcd, struct urb *urb) {
    if (usb_pipeint(urb->pipe)) {
        int retval;

        retval = rh_status_urb(hcd, urb);
        return retval;
    }
    if (usb_pipecontrol(urb->pipe))
        return rh_call_control(hcd, urb);
    else
        return -EINVAL;
}


void usb_rh_status_dequeue(struct usb_hcd *hcd, struct urb *urb) {
    /* note:  always a synchronous unlink */
    hcd->rh_urb = NULL;
    urb->hcpriv = 0;
    usb_hcd_giveback_urb(hcd, urb);
}


void usb_bus_get(struct usb_bus *bus) {
    bus->refcnt++;
}

void usb_bus_put(struct usb_bus *bus) {
    if (--bus->refcnt == 0)
        free(bus);
}


/**
 * usb_bus_init - shared initialization code
 * @bus: the bus structure being initialized
 *
 * This code is used to initialize a usb_bus structure, memory for which is
 * separately managed.
 */
void usb_bus_init(struct usb_bus *bus) {
    memset(&bus->devmap, 0, sizeof(struct usb_devmap));

    bus->devnum_next = 1;

    bus->root_hub    = NULL;
    bus->hcpriv      = NULL;
    bus->busnum      = -1;

    bus->refcnt      = 1;
}

/**
 * usb_register_bus - registers the USB host controller with the usb core
 * @bus: pointer to the bus to register
 *
 * Assigns a bus number.
 */
void usb_register_bus(struct usb_bus *bus) {
    int busnum;

    busnum = find_next_zero_bit(busmap.busmap, USB_MAXBUS, 1);
    if (busnum < USB_MAXBUS) {
        set_bit(busnum, busmap.busmap);
        bus->busnum = busnum;
    } else
        warn("too many buses");

    usb_bus_get(bus);

    usbprintk("new USB bus registered, assigned bus number %d\n", bus->busnum);
}

/**
 * usb_deregister_bus - deregisters the USB host controller
 * @bus: pointer to the bus to deregister
 *
 * Recycles the bus number.
 */
void usb_deregister_bus(struct usb_bus *bus) {
    usbprintk("USB bus %d deregistered\n", bus->busnum);

    /*
     * NOTE: make sure that all the devices are removed by the
     * controller code, as well as having it call this when cleaning
     * itself up
     */
    clear_bit(bus->busnum, busmap.busmap);

    usb_bus_put(bus);
}

/**
 * usb_register_root_hub - called by HCD to register its root hub
 * @usb_dev: the usb root hub device to be registered.
 *
 * The USB host controller calls this function to register the root hub
 * properly with the USB subsystem.
 */
int usb_register_root_hub(struct usb_device *usb_dev) {
    int retval;

    usb_dev->state = USB_STATE_DEFAULT;
    retval         = usb_new_device(usb_dev);
    if (retval)
        usbprintk("can't register root hub for %s, %d\n", usb_dev->bus->bus_name, retval);
    return retval;
}


/**
 * usb_calc_bus_time - approximate periodic transaction time in nanoseconds
 * @speed: from dev->speed; USB_SPEED_{LOW,FULL}
 * @is_input: true iff the transaction sends data to the host
 * @bytecount: how many bytes in the transaction.
 *
 * Returns approximate bus time in nanoseconds for a periodic transaction.
 * See USB 2.0 spec section 5.11.3; only periodic transfers need to be
 * scheduled in software, this function is only used for such scheduling.
 */
long usb_calc_bus_time(int speed, int is_input, int bytecount) {
    unsigned long tmp;

    switch (speed) {
    case USB_SPEED_LOW: /* INTR only */
        if (is_input) {
            tmp = (67667L * (31L + 10L * BitTime(bytecount))) / 1000L;
            return (64060L + (2 * BW_HUB_LS_SETUP) + BW_HOST_DELAY + tmp);
        } else {
            tmp = (66700L * (31L + 10L * BitTime(bytecount))) / 1000L;
            return (64107L + (2 * BW_HUB_LS_SETUP) + BW_HOST_DELAY + tmp);
        }
    case USB_SPEED_FULL: /* INTR only */
        tmp = (8354L * (31L + 10L * BitTime(bytecount))) / 1000L;
        return (9107L + BW_HOST_DELAY + tmp);
    default:
        dbg("bogus device speed!");
        return -1;
    }
}

/*
 * Generic HC operations.
 */


/* called for each new device, for hcd-private init */
static int hcd_alloc_dev(struct usb_device *udev) {
    struct hcd_dev *dev;
    struct usb_hcd *hcd;

    if (!udev || udev->hcpriv)
        return -EINVAL;
    if (!udev->bus || !udev->bus->hcpriv)
        return -ENODEV;
    hcd = udev->bus->hcpriv;
    if (hcd->state == USB_STATE_QUIESCING)
        return -ENOLINK;

    dev = (struct hcd_dev *)malloc(sizeof *dev);
    if (dev == NULL)
        return -ENOMEM;
    memset(dev, 0, sizeof *dev);

    INIT_LIST_HEAD(&dev->dev_list);
    INIT_LIST_HEAD(&dev->urb_list);

    list_add(&dev->dev_list, &hcd->dev_list);
    // refcount is implicit
    udev->hcpriv = dev;

    return 0;
}


static void urb_unlink(struct urb *urb) {
    struct usb_device *dev;

    /* clear all state linking urb to this dev (and hcd) */

    list_del_init(&urb->urb_list);
    dev = urb->dev;
    usb_put_dev(dev);
}


/* may be called in any context with a valid urb->dev usecount
 * caller surrenders "ownership" of urb
 * expects usb_submit_urb() to have sanity checked and conditioned all
 * inputs in the urb
 */
static int hcd_submit_urb(struct urb *urb) {
    int             status;
    struct usb_hcd *hcd = urb->dev->bus->hcpriv;
    struct hcd_dev *dev = urb->dev->hcpriv;


    if (!hcd || !dev)
        return -ENODEV;
    /*
     * Atomically queue the urb,  first to our records, then to the HCD.
     * urb->status changes on i/o completion (normal or fault) or unlinking.
     */

    // FIXME:  verify that quiescing hc works right (RH cleans up)

    if (HCD_IS_RUNNING(hcd->state) && hcd->state != USB_STATE_QUIESCING) {
        usb_get_dev(urb->dev);
        list_add_tail(&urb->urb_list, &dev->urb_list);
        status = 0;
    } else {
        INIT_LIST_HEAD(&urb->urb_list);
        status = -ESHUTDOWN;
    }
    if (status)
        return status;

    /* increment urb's reference count as part of giving it to the HCD
     * (which now controls it).  HCD guarantees that it either returns
     * an error or calls giveback(), but not both.
     */

    urb = usb_get_urb(urb);
    if (urb->dev == hcd->self.root_hub) {
        /* The root hub isn't real, its answers are written by the CPU
         * to urb->transfer_buffer.
         */
        urb->transfer_flags |= URB_NO_DMA_MAP;
        status = rh_urb_enqueue(hcd, urb);
        goto done;
    }

    /* lower level hcd code should use *_dma exclusively,
     * unless it uses pio or talks to another transport.
     */
    if (!(urb->transfer_flags & URB_NO_DMA_MAP)) {
        if (usb_pipecontrol(urb->pipe))
            urb->setup_dma = dma_address(urb->setup_packet);
        if (urb->transfer_buffer_length != 0)
            urb->transfer_dma = dma_address(urb->transfer_buffer);
    }

    status = hcd->driver->urb_enqueue(hcd, urb);
done:
    if (status) {
        usb_put_urb(urb);
        urb_unlink(urb);
    }
    return status;
}


/* this makes the hcd giveback() the urb more quickly, by kicking it
 * off hardware queues (which may take a while) and returning it as
 * soon as practical.  we've already set up the urb's return status,
 * but we can't know if the callback completed already.
 */
static void
unlink1(struct usb_hcd *hcd, struct urb *urb) {
    if (urb == hcd->rh_urb)
        usb_rh_status_dequeue(hcd, urb);
    else {
        int value;

        /* failures "should" be harmless */
        value = hcd->driver->urb_dequeue(hcd, urb);
        if (value != 0)
            usbprintk("dequeue %p --> %d\n", urb, value);
    }
}

struct completion_splice { // modified urb context:
    /* did we complete? */
    int            done;

    /* original urb data */
    usb_complete_t complete;
    void          *context;
};

static void unlink_complete(struct urb *urb) {
    struct completion_splice *splice;

    splice        = (struct completion_splice *)urb->context;

    /* issue original completion call */
    urb->complete = splice->complete;
    urb->context  = splice->context;
    urb->complete(urb);

    /* then let the synchronous unlink call complete */
    splice->done = 1;
}

/*
 * Waits until the urb is given back.
 *
 * caller guarantees urb won't be recycled till both unlink()
 * and the urb's completion function return
 */
static int hcd_unlink_urb(struct urb *urb) {
    struct hcd_dev          *dev;
    struct usb_hcd          *hcd = 0;
    struct completion_splice splice;
    int                      retval;

    if (!urb)
        return -EINVAL;

    if (!urb->dev || !urb->dev->bus) {
        retval = -ENODEV;
        goto done;
    }

    dev = urb->dev->hcpriv;
    hcd = urb->dev->bus->hcpriv;
    if (!dev || !hcd) {
        retval = -ENODEV;
        goto done;
    }

    if (!urb->hcpriv) {
        retval = -EINVAL;
        goto done;
    }

    /* Any status except -EINPROGRESS means something already started to
     * unlink this URB from the hardware.  So there's no more work to do.
     *
     * FIXME use better explicit urb state
     */
    if (urb->status != -EINPROGRESS) {
        retval = -EBUSY;
        goto done;
    }

    /* wait until the urb's completion fires.  the lower level hcd code is
     * always async; an intercepted completion tells when it's done.
     */
    splice.done     = 0;
    splice.complete = urb->complete;
    splice.context  = urb->context;
    urb->complete   = unlink_complete;
    urb->context    = &splice;
    urb->status     = -ENOENT;

    // FIXME remove splicing, so this becomes unlink1 (hcd, urb);
    if (urb == hcd->rh_urb) {
        usb_rh_status_dequeue(hcd, urb);
        retval = 0;
    } else {
        retval = hcd->driver->urb_dequeue(hcd, urb);

        /* hcds shouldn't really fail these calls, but... */
        if (retval) {
            usbprintk("dequeue %p --> %d\n", urb, retval);
            urb->complete = splice.complete;
            urb->context  = splice.context;
            goto done;
        }
    }

    /* wait till giveback */
    usb_wait(1000, &splice.done);
    return 0;

done:
    if (retval)
        usbprintk("hcd_unlink_urb %p fail %d\n", urb, retval);
    return retval;
}


/* disables the endpoint: cancels any pending urbs, then synchronizes with
 * the hcd to make sure all endpoint state is gone from hardware. use for
 * set_configuration, set_interface, driver removal, physical disconnect.
 *
 * example:  a qh stored in hcd_dev.ep[], holding state related to endpoint
 * type, maxpacket size, toggle, halt status, and scheduling.
 */
static void hcd_endpoint_disable(struct usb_device *udev, int endpoint) {
    struct hcd_dev *dev;
    struct usb_hcd *hcd;
    struct urb     *urb;
    unsigned        epnum = endpoint & USB_ENDPOINT_NUMBER_MASK;

    dev                   = udev->hcpriv;
    hcd                   = udev->bus->hcpriv;

rescan:
    /* (re)block new requests, as best we can */
    if (endpoint & USB_DIR_IN) {
        usb_endpoint_halt(udev, epnum, 0);
        udev->epmaxpacketin[epnum] = 0;
    } else {
        usb_endpoint_halt(udev, epnum, 1);
        udev->epmaxpacketout[epnum] = 0;
    }

    /* then kill any current requests */
    list_for_each_entry(urb, &dev->urb_list, urb_list) {
        int tmp = urb->pipe;

        /* ignore urbs for other endpoints */
        if (usb_pipeendpoint(tmp) != epnum)
            continue;
        if ((tmp ^ endpoint) & USB_DIR_IN)
            continue;

        if (urb->status != -EINPROGRESS)
            continue;
        usb_get_urb(urb);

        tmp = urb->status;
        if (tmp == -EINPROGRESS)
            urb->status = -ESHUTDOWN;

        /* kick hcd unless it's already returning this */
        if (tmp == -EINPROGRESS) {
            tmp = urb->pipe;
            unlink1(hcd, urb);
            usbprintk("shutdown urb %p pipe %08x ep%d%s%s\n", urb, tmp, usb_pipeendpoint(tmp), (tmp & USB_DIR_IN) ? "in" : "out", ({ char *s; \
                 switch (usb_pipetype (tmp)) { \
                 case PIPE_CONTROL:    s = ""; break; \
                 case PIPE_BULK:    s = "-bulk"; break; \
                 case PIPE_INTERRUPT:    s = "-intr"; break; \
                 default:         s = "-iso"; break; \
                }; s; }));
        }
        usb_put_urb(urb);

        /* list contents may have changed */
        goto rescan;
    }

    /* synchronize with the hardware, so old configuration state
     * clears out immediately (and will be freed).
     */
    if (hcd->driver->endpoint_disable)
        hcd->driver->endpoint_disable(hcd, dev, endpoint);
}


/* called when a device is freed, for hcd-private cleanup.
 * we're guaranteed that the device is fully quiesced.  also, that each
 * endpoint has been hcd_endpoint_disabled.
 */

static int hcd_free_dev(struct usb_device *udev) {
    struct hcd_dev *dev;

    if (!udev || !udev->hcpriv)
        return -EINVAL;

    if (!udev->bus || !udev->bus->hcpriv)
        return -ENODEV;

    // should udev->devnum == -1 ??

    dev = udev->hcpriv;

    /* device driver problem with refcounts? */
    if (!list_empty(&dev->urb_list)) {
        usbprintk("free busy dev, %s devnum %d (bug!)\n", udev->bus->bus_name, udev->devnum);
        return -EINVAL;
    }

    list_del(&dev->dev_list);
    udev->hcpriv = NULL;

    free(dev);
    return 0;
}

/*
 * usb_hcd_operations - adapts usb_bus framework to HCD framework (bus glue)
 */
struct usb_operations usb_hcd_operations = {
    .allocate     = hcd_alloc_dev,
    .submit_urb   = hcd_submit_urb,
    .unlink_urb   = hcd_unlink_urb,
    .deallocate   = hcd_free_dev,
    .buffer_alloc = hcd_buffer_alloc,
    .buffer_free  = hcd_buffer_free,
    .disable      = hcd_endpoint_disable,
};


/**
 * usb_hcd_giveback_urb - return URB from HCD to device driver
 * @hcd: host controller returning the URB
 * @urb: urb being returned to the USB device driver.
 *
 * This hands the URB from HCD to its USB device driver, using its
 * completion function.  The HCD has freed all per-urb resources
 * (and is done using urb->hcpriv).  The device driver won't cause problems
 * if it frees, modifies, or resubmits this URB.
 */
void usb_hcd_giveback_urb(struct usb_hcd *hcd, struct urb *urb) {
    urb_unlink(urb);

    /* pass ownership to the completion handler */
    urb->complete(urb);
    usb_put_urb(urb);
}


/* The next transfer that nobody finished yet */
static struct urb *next_pending_urb(struct usb_hcd *hcd) {
    struct hcd_dev *dev;
    struct urb     *urb;

    list_for_each_entry(dev, &hcd->dev_list, dev_list) {
        list_for_each_entry(urb, &dev->urb_list, urb_list) {
            if (urb->status == -EINPROGRESS)
                return urb;
        }
    }
    return NULL;
}

/* The controller died while operations may still have been pending */
static void usb_hc_died(struct usb_hcd *hcd) {
    struct urb *urb;

    /* The controller won't finish these anymore. Give them back, someone may
     * be waiting. That can change the lists, so always start from the beginning.
     */
    while ((urb = next_pending_urb(hcd)) != NULL) {
        usbprintk("shutdown %s urb %p pipe %x\n", hcd->self.bus_name, urb, urb->pipe);
        urb->status = -ESHUTDOWN;
        unlink1(hcd, urb);
    }

    hcd->driver->stop(hcd);
}


/**
 * usb_poll - handles everything the controller has done since the last time
 *
 * Calls the completion functions of the finished transfers. It never waits.
 */
void usb_poll(void) {
    struct usb_hcd *hcd = running_hcd;
    int             start;

    if (!hcd)
        return;

    rh_report_status(hcd);

    start = hcd->state;
    if (start == USB_STATE_HALT)
        return;

    hcd->driver->irq(hcd);
    if (hcd->state != start && hcd->state == USB_STATE_HALT)
        usb_hc_died(hcd);
}

/**
 * usb_wait - keeps the USB going for some time
 * @ms: for how long
 * @done: stops earlier once this isn't 0. NULL to always wait for that long.
 *
 * Never use wait_ms() in the USB code. It may run in interrupt context, where
 * wait_ms() may wait forever for the timer interrupt and reenters whatever
 * cromwellLoop() was doing (LwIP for example).
 */
void usb_wait(int ms, const int *done) {
    for (;;) {
        usb_poll();
        if ((done && *done) || ms-- <= 0)
            return;
        wait_ms_blocking(1);
    }
}

/**
 * usb_hcd_start - starts the controller, and finds what's connected to it
 * @driver: its driver
 * @regs: its registers
 */
int usb_hcd_start(const struct hc_driver *driver, void *regs) {
    struct usb_hcd *hcd = driver->hcd_alloc();
    int             retval;

    if (hcd == NULL) {
        err("no memory for %s", driver->description);
        return -ENOMEM;
    }

    hcd->driver       = driver;
    hcd->description  = driver->description;
    hcd->product_desc = "PCI";
    hcd->regs         = regs;

    usb_bus_init(&hcd->self);
    hcd->self.bus_name = "OHCI";
    hcd->self.op       = &usb_hcd_operations;
    hcd->self.hcpriv   = hcd;
    INIT_LIST_HEAD(&hcd->dev_list);
    usb_register_bus(&hcd->self);

    running_hcd = hcd;
    retval      = driver->start(hcd);
    if (retval < 0)
        usb_hcd_stop();

    return retval;
}

/**
 * usb_hcd_stop - disconnects everything and stops the controller
 */
void usb_hcd_stop(void) {
    struct usb_hcd    *hcd = running_hcd;
    struct usb_device *hub;

    if (!hcd)
        return;
    usbprintk("remove, state %x\n", hcd->state);

    /* A dead controller was already stopped, its interrupts must stay ignored */
    if (HCD_IS_RUNNING(hcd->state))
        hcd->state = USB_STATE_QUIESCING;

    hub = hcd->self.root_hub;
    usb_disconnect(&hub);

    hcd->driver->stop(hcd);
    hcd->state  = USB_STATE_HALT;
    running_hcd = NULL;

    usb_deregister_bus(&hcd->self);
    if (hcd->self.refcnt != 1) {
        usbprintk("dangling refs (%d) to bus %d!\n", hcd->self.refcnt - 1, hcd->self.busnum);
    }
    hcd->driver->hcd_free(hcd);
}
