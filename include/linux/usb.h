#ifndef __LINUX_USB_H
#define __LINUX_USB_H


#include "usb_ch9.h"

struct usb_device;


/*
 * Host-side wrappers for standard USB descriptors ... these are parsed
 * from the data provided by devices.  Parsing turns them from a flat
 * sequence of descriptors into a hierarchy:
 *
 *  - devices have one (usually) or more configs;
 *  - configs have one (often) or more interfaces;
 *  - interfaces have one (usually) or more settings;
 *  - each interface setting has zero or (usually) more endpoints.
 *
 * And there might be other descriptors mixed in with those.
 *
 * Devices may also have class-specific or vendor-specific descriptors.
 */

/* host-side wrapper for parsed endpoint descriptors */
struct usb_host_endpoint {
    struct usb_endpoint_descriptor desc;

    unsigned char                 *extra; /* Extra descriptors */
    int                            extralen;
};

/* host-side wrapper for one interface setting's parsed descriptors */
struct usb_host_interface {
    struct usb_interface_descriptor desc;

    /* array of desc.bNumEndpoint endpoints associated with this
     * interface setting.  these will be in no particular order.
     */
    struct usb_host_endpoint       *endpoint;

    unsigned char                  *extra; /* Extra descriptors */
    int                             extralen;
};

/**
 * struct usb_interface - what usb device drivers talk to
 * @altsetting: array of interface descriptors, one for each alternate
 *     setting that may be selected.  Each one includes a set of
 *     endpoint configurations and will be in numberic order,
 *     0..num_altsetting.
 * @num_altsetting: number of altsettings defined.
 * @act_altsetting: index of current altsetting.  this number is always
 *    less than num_altsetting.  after the device is configured, each
 *    interface uses its default setting of zero.
 * @max_altsetting:
 * @dev: driver model's view of this device
 *
 * USB device drivers attach to interfaces on a physical device.  Each
 * interface encapsulates a single high level function, such as feeding
 * an audio stream to a speaker or reporting a change in a volume control.
 * Many USB devices only have one interface.  The protocol used to talk to
 * an interface's endpoints can be defined in a usb "class" specification,
 * or by a product's vendor.  The (default) control endpoint is part of
 * every interface, but is never listed among the interface's descriptors.
 *
 * The driver that is bound to the interface can use standard driver model
 * calls such as dev_get_drvdata() on the dev member of this structure.
 *
 * Each interface may have alternate settings.  The initial configuration
 * of a device sets the first of these, but the device driver can change
 * that setting using usb_set_interface().  Alternate settings are often
 * used to control the the use of periodic endpoints, such as by having
 * different endpoints use different amounts of reserved USB bandwidth.
 */
struct usb_interface {
    /* array of alternate settings for this interface.
     * these will be in numeric order, 0..num_altsettting
     */
    struct usb_host_interface *altsetting;

    unsigned                   act_altsetting; /* active alternate setting */
    unsigned                   num_altsetting; /* number of alternate settings */
    unsigned                   max_altsetting; /* total memory allocated */

    struct usb_driver         *driver; /* driver */
    struct device              dev;    /* interface specific device info */
};
#define to_usb_interface(d)           container_of(d, struct usb_interface, dev)
#define interface_to_usbdev(intf) \
    container_of(intf->dev.parent, struct usb_device, dev)

static inline void *usb_get_intfdata(struct usb_interface *intf) {
    return dev_get_drvdata(&intf->dev);
}

static inline void usb_set_intfdata(struct usb_interface *intf, void *data) {
    dev_set_drvdata(&intf->dev, data);
}

/* USB_DT_CONFIG: Configuration descriptor information.
 *
 * USB_DT_OTHER_SPEED_CONFIG is the same descriptor, except that the
 * descriptor type is different.  Highspeed-capable devices can look
 * different depending on what speed they're currently running.  Only
 * devices with a USB_DT_DEVICE_QUALIFIER have an OTHER_SPEED_CONFIG.
 */
struct usb_host_config {
    struct usb_config_descriptor desc;

    /* the interfaces associated with this configuration
     * these will be in numeric order, 0..desc.bNumInterfaces
     */
    struct usb_interface        *interface;

    unsigned char               *extra; /* Extra descriptors */
    int                          extralen;
};

/* -------------------------------------------------------------------------- */

struct usb_operations;

/* USB device number allocation bitmap */
struct usb_devmap {
    unsigned long devicemap[128 / (8 * sizeof(unsigned long))];
};

/*
 * Allocated per bus (tree of devices) we have:
 */
struct usb_bus {
    struct device         *controller; /* host/master side hardware */
    int                    busnum;     /* Bus number (in order of reg) */
    char                  *bus_name;   /* stable id (PCI slot_name etc) */

    int                    devnum_next; /* Next open device number in round-robin allocation */

    struct usb_devmap      devmap;   /* device address allocation map */
    struct usb_operations *op;       /* Operations (specific to the HC) */
    struct usb_device     *root_hub; /* Root hub */
    struct list_head       bus_list; /* list of busses */
    void                  *hcpriv;   /* Host Controller private data */

    atomic_t               refcnt;
};


/* -------------------------------------------------------------------------- */

/* This is arbitrary.
 * From USB 2.0 spec Table 11-13, offset 7, a hub can
 * have up to 255 ports. The most yet reported is 10.
 */
#define USB_MAXCHILDREN (16)

struct usb_device {
    int                          devnum;      /* Address on USB bus */
    char                         devpath[16]; /* Use in messages: /port/port/... */
    enum usb_device_state        state;       /* configured, not attached, etc */
    enum usb_device_speed        speed;       /* high/full/low (or error) */

    unsigned int                 toggle[2];          /* one bit for each endpoint ([0] = IN, [1] = OUT) */
    unsigned int                 halted[2];          /* endpoint halts; one bit per endpoint # & direction; */
                                                     /* [0] = IN, [1] = OUT */
    int                          epmaxpacketin[16];  /* INput endpoint specific maximums */
    int                          epmaxpacketout[16]; /* OUTput endpoint specific maximums */

    struct usb_device           *parent; /* our hub, unless we're the root */
    struct usb_bus              *bus;    /* Bus we're part of */

    struct device                dev; /* Generic device interface */

    struct usb_device_descriptor descriptor; /* Descriptor */
    struct usb_host_config      *config;     /* All of the configs */
    struct usb_host_config      *actconfig;  /* the active configuration */

    unsigned char              **rawdescriptors; /* Raw descriptors for each config */

    int                          have_langid;   /* whether string_langid is valid yet */
    int                          string_langid; /* language ID for strings */

    void                        *hcpriv; /* Host Controller private data */

    /*
     * Child devices - these can be either new devices
     * (if this is a hub device), or different instances
     * of this same device.
     *
     * Each instance needs its own set of data structures.
     */

    int                          maxchild; /* Number of ports if hub */
    struct usb_device           *children[USB_MAXCHILDREN];
};
#define to_usb_device(d) container_of(d, struct usb_device, dev)

extern struct usb_device    *usb_alloc_dev(struct usb_device *parent, struct usb_bus *);
extern struct usb_device    *usb_get_dev(struct usb_device *dev);
extern void                  usb_put_dev(struct usb_device *dev);

/* mostly for devices emulating SCSI over USB */
extern int                   usb_reset_device(struct usb_device *dev);

extern void                  usb_driver_release_interface(struct usb_driver    *driver,
                                                          struct usb_interface *iface);
const struct usb_device_id  *usb_match_id(struct usb_interface       *interface,
                                          const struct usb_device_id *id);

extern struct usb_interface *usb_ifnum_to_if(struct usb_device *dev, unsigned ifnum);


#define USB_DEVICE_ID_MATCH_DEVICE             (USB_DEVICE_ID_MATCH_VENDOR | USB_DEVICE_ID_MATCH_PRODUCT)
#define USB_DEVICE_ID_MATCH_INT_INFO \
    (USB_DEVICE_ID_MATCH_INT_CLASS | USB_DEVICE_ID_MATCH_INT_SUBCLASS | USB_DEVICE_ID_MATCH_INT_PROTOCOL)

/**
 * USB_DEVICE - macro used to describe a specific usb device
 * @vend: the 16 bit USB Vendor ID
 * @prod: the 16 bit USB Product ID
 *
 * This macro is used to create a struct usb_device_id that matches a
 * specific device.
 */
#define USB_DEVICE(vend, prod) \
    .match_flags = USB_DEVICE_ID_MATCH_DEVICE, .idVendor = (vend), .idProduct = (prod)

/**
 * USB_INTERFACE_INFO - macro used to describe a class of usb interfaces
 * @cl: bInterfaceClass value
 * @sc: bInterfaceSubClass value
 * @pr: bInterfaceProtocol value
 *
 * This macro is used to create a struct usb_device_id that matches a
 * specific class of interfaces.
 */
#define USB_INTERFACE_INFO(cl, sc, pr) \
    .match_flags = USB_DEVICE_ID_MATCH_INT_INFO, .bInterfaceClass = (cl), .bInterfaceSubClass = (sc), .bInterfaceProtocol = (pr)

/* -------------------------------------------------------------------------- */

/**
 * struct usb_driver - identifies USB driver to usbcore
 * @owner: Pointer to the module owner of this driver; initialize
 *    it using THIS_MODULE.
 * @name: The driver name should be unique among USB drivers,
 *    and should normally be the same as the module name.
 * @probe: Called to see if the driver is willing to manage a particular
 *    interface on a device.  If it is, probe returns zero and uses
 *    dev_set_drvdata() to associate driver-specific data with the
 *    interface.  It may also use usb_set_interface() to specify the
 *    appropriate altsetting.  If unwilling to manage the interface,
 *    return a negative errno value.
 * @disconnect: Called when the interface is no longer accessible, usually
 *    because its device has been (or is being) disconnected or the
 *    driver module is being unloaded.
 * @id_table: USB drivers use ID table to support hotplugging.
 *    Export this with MODULE_DEVICE_TABLE(usb,...).  This must be set
 *    or your driver's probe function will never get called.
 *
 * USB drivers must provide a name, probe() and disconnect() methods,
 * and an id_table.  Other driver fields are optional.
 *
 * The id_table is used in hotplugging.  It holds a set of descriptors,
 * and specialized data may be associated with each entry.  That table
 * is used by both user and kernel mode hotplugging support.
 *
 * The probe() and disconnect() methods are called in a context where
 * they can sleep, but they should avoid abusing the privilege.  Most
 * work to connect to a device should be done when the device is opened,
 * and undone at the last close.  The disconnect code needs to address
 * concurrency issues with respect to open() and close() methods, as
 * well as forcing all pending I/O requests to complete (by unlinking
 * them as necessary, and blocking until the unlinks complete).
 */
struct usb_driver {
    struct module *owner;

    const char    *name;

    int (*probe)(struct usb_interface       *intf,
                 const struct usb_device_id *id);

    void (*disconnect)(struct usb_interface *intf);

    const struct usb_device_id *id_table;

    struct device_driver        driver;

    struct semaphore            serialize;
};
#define to_usb_driver(d) container_of(d, struct usb_driver, driver)

extern struct bus_type usb_bus_type;

/*
 * use these in module_init()/module_exit()
 * and don't forget MODULE_DEVICE_TABLE(usb, ...)
 */
extern int  usb_register(struct usb_driver *);
extern void usb_deregister(struct usb_driver *);

extern int  usb_device_probe(struct device *dev);
extern int  usb_device_remove(struct device *dev);

/* -------------------------------------------------------------------------- */

/*
 * URB support, for asynchronous request completions
 */

/*
 * urb->transfer_flags:
 */
#define URB_SHORT_NOT_OK 0x0001 /* report short reads as errors */
#define URB_NO_DMA_MAP   0x0004 /* urb->*_dma are valid on submit */
#define URB_ASYNC_UNLINK 0x0008 /* usb_unlink_urb() returns asap */
#define URB_ZERO_PACKET  0x0040 /* Finish bulk OUTs with short packet */
#define URB_NO_INTERRUPT 0x0080 /* HINT: no non-error interrupt needed */

struct urb;
struct pt_regs;

typedef void (*usb_complete_t)(struct urb *, struct pt_regs *);

/**
 * struct urb - USB Request Block
 * @urb_list: For use by current owner of the URB.
 * @pipe: Holds endpoint number, direction, type, and more.
 *    Create these values with the six macros available;
 *    usb_{snd,rcv}TYPEpipe(dev,endpoint), where the type is "ctrl"
 *    (control), "bulk", or "int" (interrupt).
 *    For example usb_sndbulkpipe() or usb_rcvintpipe().  Endpoint
 *    numbers range from zero to fifteen.  Note that "in" endpoint two
 *    is a different endpoint (and pipe) from "out" endpoint two.
 *    The current configuration controls the existence, type, and
 *    maximum packet size of any given endpoint.
 * @dev: Identifies the USB device to perform the request.
 * @status: This is read in completion functions to get the
 *    status of the request.
 * @transfer_flags: A variety of flags may be used to affect how URB
 *    submission, unlinking, or operation are handled.  Different
 *    kinds of URB can use different flags.
 * @transfer_buffer:  This identifies the buffer to (or from) which
 *     the I/O request will be performed (unless URB_NO_DMA_MAP is set).
 *    This buffer must be suitable for DMA; allocate it with kmalloc()
 *    or equivalent.  For transfers to "in" endpoints, contents of
 *    this buffer will be modified.  This buffer is used for data
 *    phases of control transfers.
 * @transfer_dma: When transfer_flags includes URB_NO_DMA_MAP, the device
 *     driver is saying that it provided this DMA address, which the host
 *     controller driver should use instead of the transfer_buffer.
 * @transfer_buffer_length: How big is transfer_buffer.  The transfer may
 *    be broken up into chunks according to the current maximum packet
 *    size for the endpoint, which is a function of the configuration
 *    and is encoded in the pipe.  When the length is zero, neither
 *    transfer_buffer nor transfer_dma is used.
 * @actual_length: This is read in completion functions, and
 *    it tells how many bytes (out of transfer_buffer_length) were
 *    transferred.  It will normally be the same as requested, unless
 *    either an error was reported or a short read was performed.
 *    The URB_SHORT_NOT_OK transfer flag may be used to make such
 *    short reads be reported as errors.
 * @setup_packet: Only used for control transfers, this points to eight bytes
 *    of setup data.  Control transfers always start by sending this data
 *    to the device.  Then transfer_buffer is read or written, if needed.
 *    (Not used when URB_NO_DMA_MAP is set.)
 * @setup_dma: For control transfers with URB_NO_DMA_MAP set, the device
 *     driver has provided this DMA address for the setup packet.  The
 *     host controller driver should use this instead of setup_buffer.
 *     If there is a data phase, its buffer is identified by transfer_dma.
 * @interval: Specifies the polling interval for interrupt transfers.
 *    The units are frames (milliseconds).
 * @context: For use in completion functions.  This normally points to
 *    request-specific driver context.
 * @complete: Completion handler. This URB is passed as the parameter to the
 *    completion function.  The completion function may then do what
 *    it likes with the URB, including resubmitting or freeing it.
 *
 * This structure identifies USB transfer requests.  URBs must be allocated by
 * calling usb_alloc_urb() and freed with a call to usb_free_urb().
 * Initialization may be done using various usb_fill_*_urb() functions.  URBs
 * are submitted using usb_submit_urb(), and pending requests may be canceled
 * using usb_unlink_urb().
 *
 * Data Transfer Buffers:
 *
 * Normally drivers provide I/O buffers allocated with kmalloc() or otherwise
 * taken from the general page pool.  That is provided by transfer_buffer
 * (control requests also use setup_packet), and host controller drivers
 * perform a dma mapping (and unmapping) for each buffer transferred.  Those
 * mapping operations can be expensive on some platforms (perhaps using a dma
 * bounce buffer or talking to an IOMMU),
 * although they're cheap on commodity x86 and ppc hardware.
 *
 * Alternatively, drivers may pass the URB_NO_DMA_MAP transfer flag, which
 * tells the host controller driver that no such mapping is needed since
 * the device driver is DMA-aware.  For example, they might allocate a DMA
 * buffer with usb_buffer_alloc().
 * When this transfer flag is provided, host controller drivers will use the
 * dma addresses found in the transfer_dma and/or setup_dma fields rather than
 * determing a dma address themselves.
 *
 * Initialization:
 *
 * All URBs submitted must initialize dev, pipe,
 * transfer_flags (may be zero), complete.
 * The URB_ASYNC_UNLINK transfer flag affects later invocations of
 * the usb_unlink_urb() routine.
 *
 * All URBs must also initialize
 * transfer_buffer and transfer_buffer_length.  They may provide the
 * URB_SHORT_NOT_OK transfer flag, indicating that short reads are
 * to be treated as errors; that flag is invalid for write requests.
 *
 * Bulk URBs may
 * use the URB_ZERO_PACKET transfer flag, indicating that bulk OUT transfers
 * should always terminate with a short packet, even if it means adding an
 * extra zero length packet.
 *
 * Control URBs must provide a setup_packet.
 *
 * Interrupt UBS must provide an interval, saying how often (in milliseconds)
 * to poll for transfers.  After the URB has been submitted, the interval
 * field reflects how the transfer was actually scheduled.
 * The polling interval may be more frequent than requested.
 *
 * Isochronous transfers are not supported.
 *
 * Completion Callbacks:
 *
 * The completion callback is made in_interrupt(), and one of the first
 * things that a completion handler should do is check the status field.
 * The status field is provided for all URBs.  It is used to report
 * unlinked URBs, and status for all transfers.  It should not
 * be examined before the URB is returned to the completion handler.
 *
 * The context field is normally used to link URBs back to the relevant
 * driver or request state.
 *
 * When completion callback is invoked, the
 * actual_length field tells how many bytes were transferred.
 */
struct urb {
    spinlock_t                       lock;                   /* lock for the URB */
    atomic_t                         count;                  /* reference count of the URB */
    void                            *hcpriv;                 /* private data for host controller */
    struct list_head                 urb_list;               /* list pointer to all active urbs */
    struct usb_device               *dev;                    /* (in) pointer to associated device */
    unsigned int                     pipe;                   /* (in) pipe information */
    int                              status;                 /* (return) non-ISO status */
    unsigned int                     transfer_flags;         /* (in) URB_SHORT_NOT_OK | ...*/
    void                            *transfer_buffer;        /* (in) associated data buffer */
    dma_addr_t                       transfer_dma;           /* (in) dma addr for transfer_buffer */
    int                              transfer_buffer_length; /* (in) data buffer length */
    int                              actual_length;          /* (return) actual transfer length */
    unsigned char                   *setup_packet;           /* (in) setup packet (control only) */
    dma_addr_t                       setup_dma;              /* (in) dma addr for setup_packet */
    int                              interval;               /* (in) transfer interval (INT) */
    void                            *context;                /* (in) context for completion */
    usb_complete_t                   complete;               /* (in) completion routine */
};

/* -------------------------------------------------------------------------- */

/**
 * usb_fill_control_urb - initializes a control urb
 * @urb: pointer to the urb to initialize.
 * @dev: pointer to the struct usb_device for this urb.
 * @pipe: the endpoint pipe
 * @setup_packet: pointer to the setup_packet buffer
 * @transfer_buffer: pointer to the transfer buffer
 * @buffer_length: length of the transfer buffer
 * @complete: pointer to the usb_complete_t function
 * @context: what to set the urb context to.
 *
 * Initializes a control urb with the proper information needed to submit
 * it to a device.
 */
static inline void usb_fill_control_urb(struct urb        *urb,
                                        struct usb_device *dev,
                                        unsigned int       pipe,
                                        unsigned char     *setup_packet,
                                        void              *transfer_buffer,
                                        int                buffer_length,
                                        usb_complete_t     complete,
                                        void              *context) {
    spin_lock_init(&urb->lock);
    urb->dev                    = dev;
    urb->pipe                   = pipe;
    urb->setup_packet           = setup_packet;
    urb->transfer_buffer        = transfer_buffer;
    urb->transfer_buffer_length = buffer_length;
    urb->complete               = complete;
    urb->context                = context;
}

/**
 * usb_fill_bulk_urb - macro to help initialize a bulk urb
 * @urb: pointer to the urb to initialize.
 * @dev: pointer to the struct usb_device for this urb.
 * @pipe: the endpoint pipe
 * @transfer_buffer: pointer to the transfer buffer
 * @buffer_length: length of the transfer buffer
 * @complete: pointer to the usb_complete_t function
 * @context: what to set the urb context to.
 *
 * Initializes a bulk urb with the proper information needed to submit it
 * to a device.
 */
static inline void usb_fill_bulk_urb(struct urb        *urb,
                                     struct usb_device *dev,
                                     unsigned int       pipe,
                                     void              *transfer_buffer,
                                     int                buffer_length,
                                     usb_complete_t     complete,
                                     void              *context) {
    spin_lock_init(&urb->lock);
    urb->dev                    = dev;
    urb->pipe                   = pipe;
    urb->transfer_buffer        = transfer_buffer;
    urb->transfer_buffer_length = buffer_length;
    urb->complete               = complete;
    urb->context                = context;
}

/**
 * usb_fill_int_urb - macro to help initialize a interrupt urb
 * @urb: pointer to the urb to initialize.
 * @dev: pointer to the struct usb_device for this urb.
 * @pipe: the endpoint pipe
 * @transfer_buffer: pointer to the transfer buffer
 * @buffer_length: length of the transfer buffer
 * @complete: pointer to the usb_complete_t function
 * @context: what to set the urb context to.
 * @interval: what to set the urb interval to, encoded like
 *    the endpoint descriptor's bInterval value.
 *
 * Initializes a interrupt urb with the proper information needed to submit
 * it to a device.
 */
static inline void usb_fill_int_urb(struct urb        *urb,
                                    struct usb_device *dev,
                                    unsigned int       pipe,
                                    void              *transfer_buffer,
                                    int                buffer_length,
                                    usb_complete_t     complete,
                                    void              *context,
                                    int                interval) {
    spin_lock_init(&urb->lock);
    urb->dev                    = dev;
    urb->pipe                   = pipe;
    urb->transfer_buffer        = transfer_buffer;
    urb->transfer_buffer_length = buffer_length;
    urb->complete               = complete;
    urb->context                = context;
    urb->interval               = interval;
}

extern void        usb_init_urb(struct urb *urb);
extern struct urb *usb_alloc_urb(int mem_flags);
extern void        usb_free_urb(struct urb *urb);
#define usb_put_urb usb_free_urb
extern struct urb *usb_get_urb(struct urb *urb);
extern int         usb_submit_urb(struct urb *urb, int mem_flags);
extern int         usb_unlink_urb(struct urb *urb);

void       *usb_buffer_alloc(struct usb_device *dev, size_t size,
                             int mem_flags, dma_addr_t *dma);
void        usb_buffer_free(struct usb_device *dev, size_t size,
                            void *addr, dma_addr_t dma);

/*-------------------------------------------------------------------*
 *                         SYNCHRONOUS CALL SUPPORT                  *
 *-------------------------------------------------------------------*/

extern int usb_control_msg(struct usb_device *dev, unsigned int pipe,
                           __u8 request, __u8 requesttype, __u16 value, __u16 index,
                           void *data, __u16 size, int timeout);
extern int usb_bulk_msg(struct usb_device *usb_dev, unsigned int pipe,
                        void *data, int len, int *actual_length,
                        int timeout);

/* wrappers around usb_control_msg() for the most common standard requests */
extern int usb_get_descriptor(struct usb_device *dev, unsigned char desctype,
                              unsigned char descindex, void *buf, int size);
extern int usb_get_device_descriptor(struct usb_device *dev);
extern int usb_get_string(struct usb_device *dev,
                          unsigned short langid, unsigned char index, void *buf, int size);
extern int usb_string(struct usb_device *dev, int index,
                      char *buf, size_t size);

/* wrappers that also update important state inside usbcore */
extern int usb_clear_halt(struct usb_device *dev, int pipe);
extern int usb_set_configuration(struct usb_device *dev, int configuration);
extern int usb_set_interface(struct usb_device *dev, int ifnum, int alternate);

/*
 * timeouts, in seconds, used for sending/receiving control messages
 * they typically complete within a few frames (msec) after they're issued
 * USB identifies 5 second timeouts, maybe more in a few cases, and a few
 * slow devices (like some MGE Ellipse UPSes) actually push that limit.
 */
#define USB_CTRL_GET_TIMEOUT 5
#define USB_CTRL_SET_TIMEOUT 5


/* -------------------------------------------------------------------------- */

/*
 * Calling this entity a "pipe" is glorifying it. A USB pipe
 * is something embarrassingly simple: it basically consists
 * of the following information:
 *  - device number (7 bits)
 *  - endpoint number (4 bits)
 *  - current Data0/1 state (1 bit) [Historical; now gone]
 *  - direction (1 bit)
 *  - speed (1 bit) [Historical and specific to USB 1.1; now gone.]
 *  - max packet size (2 bits: 8, 16, 32 or 64) [Historical; now gone.]
 *  - pipe type (2 bits: control, interrupt, bulk, isochronous)
 *
 * That's 18 bits. Really. Nothing more. And the USB people have
 * documented these eighteen bits as some kind of glorious
 * virtual data structure.
 *
 * Let's not fall in that trap. We'll just encode it as a simple
 * unsigned int. The encoding is:
 *
 *  - max size:        bits 0-1    [Historical; now gone.]
 *  - direction:    bit 7        (0 = Host-to-Device [Out],
 *                     1 = Device-to-Host [In] ...
 *                    like endpoint bEndpointAddress)
 *  - device:        bits 8-14       ... bit positions known to uhci-hcd
 *  - endpoint:        bits 15-18      ... bit positions known to uhci-hcd
 *  - Data0/1:        bit 19        [Historical; now gone. ]
 *  - lowspeed:        bit 26        [Historical; now gone. ]
 *  - pipe type:    bits 30-31    (00 = isochronous, 01 = interrupt,
 *                     10 = control, 11 = bulk)
 *
 * Why? Because it's arbitrary, and whatever encoding we select is really
 * up to us. This one happens to share a lot of bit positions with the UHCI
 * specification, so that much of the uhci driver can just mask the bits
 * appropriately.
 */

/* NOTE:  these are not the standard USB_ENDPOINT_XFER_* values!! */
#define PIPE_ISOCHRONOUS 0
#define PIPE_INTERRUPT   1
#define PIPE_CONTROL     2
#define PIPE_BULK        3

#define usb_maxpacket(dev, pipe, out) (out                                                 \
                                           ? (dev)->epmaxpacketout[usb_pipeendpoint(pipe)] \
                                           : (dev)->epmaxpacketin[usb_pipeendpoint(pipe)])

#define usb_pipein(pipe)       ((pipe) & USB_DIR_IN)
#define usb_pipeout(pipe)      (!usb_pipein(pipe))
#define usb_pipedevice(pipe)   (((pipe) >> 8) & 0x7f)
#define usb_pipeendpoint(pipe) (((pipe) >> 15) & 0xf)
#define usb_pipetype(pipe)     (((pipe) >> 30) & 3)
#define usb_pipeint(pipe)      (usb_pipetype((pipe)) == PIPE_INTERRUPT)
#define usb_pipecontrol(pipe)  (usb_pipetype((pipe)) == PIPE_CONTROL)
#define usb_pipebulk(pipe)     (usb_pipetype((pipe)) == PIPE_BULK)

/* The D0/D1 toggle bits ... USE WITH CAUTION (they're almost hcd-internal) */
#define usb_gettoggle(dev, ep, out)      (((dev)->toggle[out] >> (ep)) & 1)
#define usb_settoggle(dev, ep, out, bit) ((dev)->toggle[out] = ((dev)->toggle[out] & ~(1 << (ep))) | ((bit) << (ep)))

/* Endpoint halt control/status ... likewise USE WITH CAUTION */
#define usb_endpoint_running(dev, ep, out) ((dev)->halted[out] &= ~(1 << (ep)))
#define usb_endpoint_halted(dev, ep, out)  ((dev)->halted[out] & (1 << (ep)))


static inline unsigned int __create_pipe(struct usb_device *dev, unsigned int endpoint) {
    return (dev->devnum << 8) | (endpoint << 15);
}

/* Create various pipes... */
#define usb_sndctrlpipe(dev, endpoint) ((PIPE_CONTROL << 30) | __create_pipe(dev, endpoint))
#define usb_rcvctrlpipe(dev, endpoint) ((PIPE_CONTROL << 30) | __create_pipe(dev, endpoint) | USB_DIR_IN)
#define usb_sndbulkpipe(dev, endpoint) ((PIPE_BULK << 30) | __create_pipe(dev, endpoint))
#define usb_rcvbulkpipe(dev, endpoint) ((PIPE_BULK << 30) | __create_pipe(dev, endpoint) | USB_DIR_IN)
#define usb_sndintpipe(dev, endpoint)  ((PIPE_INTERRUPT << 30) | __create_pipe(dev, endpoint))
#define usb_rcvintpipe(dev, endpoint)  ((PIPE_INTERRUPT << 30) | __create_pipe(dev, endpoint) | USB_DIR_IN)

/* -------------------------------------------------------------------------- */

/*
 * Debugging and troubleshooting/diagnostic helpers.
 */
void usb_show_device_descriptor(struct usb_device_descriptor *);
void usb_show_config_descriptor(struct usb_config_descriptor *);
void usb_show_interface_descriptor(struct usb_interface_descriptor *);
void usb_show_endpoint_descriptor(struct usb_endpoint_descriptor *);
void usb_show_device(struct usb_device *);
void usb_show_string(struct usb_device *dev, char *id, int index);

#ifdef DEBUG
#define dbg(format, arg...) debugSPIPrint(DEBUG_USB, KERN_DEBUG "%s: " format "\n", __FILE__, ##arg)
#else
#define dbg(format, arg...) \
    do {                    \
    } while (0)
#endif


#ifdef DEBUG_MODE
#define info(format, arg...) debugSPIPrint(DEBUG_USB_INFO, KERN_INFO __FILE__ ": " format "\n", ##arg)
#define err(format, arg...)  debugSPIPrint(DEBUG_USB_ERR, KERN_ERR __FILE__ ": " format "\n", ##arg)
#define warn(format, arg...) debugSPIPrint(DEBUG_USB_WARN, KERN_WARNING __FILE__ ": " format "\n", ##arg)
#endif

#ifndef DEBUG_MODE
#define info(format, arg...) \
    do {                     \
    } while (0)
#define err(format, arg...) \
    do {                    \
    } while (0)
#define warn(format, arg...) \
    do {                     \
    } while (0)
#endif


#endif
