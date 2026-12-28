/*
 * linux-wrapper.h
 *
 * Hard coded Linux kernel replacements for x86
 *
 * (c) 2003 Georg Acher (georg@acher.org)
 *
 * Emulation of:
 * typedefs
 * structs
 * macros
 *
 * All structs and prototypes are based on kernel source 2.5.72
 *
 * #include <standard-GPL-header.h>
 */

/*------------------------------------------------------------------------*/
/* Typedefs */
/*------------------------------------------------------------------------*/
#include "cromwell_types.h"


typedef unsigned int   __u32;
typedef unsigned short __u16;
typedef unsigned char  __u8;

typedef short          s16;

typedef unsigned int   dma_addr_t;

typedef int            atomic_t;

typedef int            irqreturn_t;

/*------------------------------------------------------------------------*/
/* Stuff from xbox/linux environment */
/*------------------------------------------------------------------------*/

#include "list.h"

#include "../lib/cromwell/cromString.h"
#include "boot.h"
#include "config.h"
#include "lib/time/timeManagement.h"
#include "string.h"

/*------------------------------------------------------------------------*/
/* General structs */
/*------------------------------------------------------------------------*/

struct timer_list {
    void (*function)(unsigned long);
    unsigned long    data;
    int              expires;
    struct list_head timer_list;
};

struct work_struct {
    void (*func)(void *);
};

struct device {
    char                  name[128];
    struct bus_type      *bus;
    int                   dma_mask;
    char                  bus_id[16];
    struct device_driver *driver;
    void                 *driver_data;
    struct device        *parent;
    void (*release)(struct device *dev);
    int refcount;
};

struct device_driver {
    char            *name;
    struct bus_type *bus;
    int (*probe)(struct device *dev);
    int (*remove)(struct device *dev);
};

struct bus_type {
    char *name;
    int (*match)(struct device *dev, struct device_driver *drv);
};

struct pt_regs {
    int a;
};
struct completion {
    unsigned int done;
};

/* from mod_devicetable.h */

struct usb_device_id {
    /* which fields to match against? */
    __u16         match_flags;

    /* Used for product specific matches; range is inclusive */
    __u16         idVendor;
    __u16         idProduct;
    __u16         bcdDevice_lo;
    __u16         bcdDevice_hi;

    /* Used for device class matches */
    __u8          bDeviceClass;
    __u8          bDeviceSubClass;
    __u8          bDeviceProtocol;

    /* Used for interface class matches */
    __u8          bInterfaceClass;
    __u8          bInterfaceSubClass;
    __u8          bInterfaceProtocol;

    /* not matched against */
    unsigned long driver_info;
};

/* Some useful macros to use to create struct usb_device_id */
#define USB_DEVICE_ID_MATCH_VENDOR       0x0001
#define USB_DEVICE_ID_MATCH_PRODUCT      0x0002
#define USB_DEVICE_ID_MATCH_DEV_LO       0x0004
#define USB_DEVICE_ID_MATCH_DEV_HI       0x0008
#define USB_DEVICE_ID_MATCH_DEV_CLASS    0x0010
#define USB_DEVICE_ID_MATCH_DEV_SUBCLASS 0x0020
#define USB_DEVICE_ID_MATCH_DEV_PROTOCOL 0x0040
#define USB_DEVICE_ID_MATCH_INT_CLASS    0x0080
#define USB_DEVICE_ID_MATCH_INT_SUBCLASS 0x0100
#define USB_DEVICE_ID_MATCH_INT_PROTOCOL 0x0200

/*------------------------------------------------------------------------*/
/* imported functions from top-level */
/*------------------------------------------------------------------------*/

void zxprintf(char *fmt, ...);
int  zxsnprintf(char *buffer, size_t s, char *fmt, ...);

/*------------------------------------------------------------------------*/
/* PCI structs (taken from linux/pci.h et al., but slightly modified) */
/*------------------------------------------------------------------------*/

struct pci_dev {
    int             vendor;
    int             device;
    struct pci_bus *bus;
    int             irq;
    char           *slot_name;
    struct device   dev;
    int             base[4];
    void           *data;
};

struct pci_bus {
    unsigned char number;
};

struct pci_device_id {
    __u32 vendor, device;       /* Vendor and device ID or PCI_ANY_ID*/
    __u32 subvendor, subdevice; /* Subsystem ID's or PCI_ANY_ID */
    __u32 class, class_mask;    /* (class,subclass,prog-if) triplet */
    unsigned long driver_data;  /* Data private to the driver */
};

/*------------------------------------------------------------------------*/
/* constant defines */
/*------------------------------------------------------------------------*/

#define HZ                   1000 /* Don't rely on that... */
#define KERN_DEBUG           "DBG: "
#define KERN_ERR             "ERR: "
#define KERN_WARNING         "WRN: "
#define KERN_INFO            "INF: "
#define GFP_KERNEL           0
#define GFP_ATOMIC           0
#define GFP_NOIO             0
#define SLAB_ATOMIC          0
#define PCI_ANY_ID           (~0)
#define PCI_CLASS_SERIAL_USB 0x0c03


/*------------------------------------------------------------------------*/
/* Access macros */
/*------------------------------------------------------------------------*/

#define dev_get_drvdata(a)    (a)->driver_data
#define dev_set_drvdata(a, b) (a)->driver_data = (b)

#define __io_virt(x)    ((void *)(x))
#define readl(addr)     (*(volatile unsigned int *)__io_virt(addr))
#define writel(b, addr) (*(volatile unsigned int *)__io_virt(addr) = (b))


/*------------------------------------------------------------------------*/
/* function wrapper macros */
/*------------------------------------------------------------------------*/
#define kmalloc(x, y) malloc(x)
#define kfree(x)      free(x)

#define snprintf(a, b, format, arg...) zxsnprintf((a), (b), format, ##arg)
#define printk(format, arg...)         zxprintf(format, ##arg)

#define atomic_inc(x)          *(x) += 1
#define atomic_dec_and_test(x) (*(x) -= 1, (*(x)) == 0)
#define atomic_set(x, a)       *(x) = a
#define atomic_read(x)         *(x)
#define ATOMIC_INIT(x)         (x)

#define DECLARE_COMPLETION(x) struct completion x

/* The USB controller uses physical addresses: the CPU's without the top bits. */
static dma_addr_t __inline__ dma_address(void *ptr) {
    return (unsigned int)ptr & 0xfffffff;
}

static void __inline__ *pci_alloc_consistent(struct pci_dev *hwdev, size_t size,
                                             dma_addr_t *dma_handle) {
    void *a;

    a           = kmalloc(size + 256, 0);          // FIXME
    a           = (void *)(((int)a + 255) & ~255); // 256 alignment
    *dma_handle = dma_address(a);

    return a;
}

#define pci_free_consistent(a, b, c, d) kfree(c)

#define wmb() __asm__ __volatile__("" : : : "memory")
#define rmb() __asm__ __volatile__("lock; addl $0,0(%%esp)" : : : "memory")

#define init_completion(x) (x)->done = 0
void wait_for_completion(struct completion *);

#define IRQ_NONE    0
#define IRQ_HANDLED 1

#define INIT_WORK(a, b, c) (a)->func = b


/*------------------------------------------------------------------------*/
/* Kernel macros */
/*------------------------------------------------------------------------*/

#define LINUX_VERSION_CODE 0x020572
#define UTS_SYSNAME        "XBOX"
#define UTS_RELEASE        "----"

#define container_of(ptr, type, member) ({                      \
        const typeof( ((type *)0)->member ) *__mptr = (ptr);    \
        (type *)( (char *)__mptr - offsetof(type,member) ); })

/* from linux/stddef.h */

#undef offsetof
#define offsetof(TYPE, MEMBER) ((size_t)&((TYPE *)0)->MEMBER)

/*------------------------------------------------------------------------*/
/* Conversion macros */
/*------------------------------------------------------------------------*/

#define __constant_cpu_to_le32(x) (x)
#define cpu_to_le16(x)            (x)
#define le16_to_cpu(x)            (x)
#define cpu_to_le32(x)            (x)
#define cpu_to_le32p(x)           (*(__u32 *)(x))
#define le32_to_cpup(x)           (*(__u32 *)(x))
#define le32_to_cpu(x)            ((unsigned int)x)
#define le16_to_cpus(x) \
    do {                \
    } while (0)
#define cpu_to_le16p(x) (*(__u16 *)(x))

/*------------------------------------------------------------------------*/
/* Debug output */
/*------------------------------------------------------------------------*/
// #define DEBUG_MODE
#include "lib/LPCMod/xblastDebug.h"
#ifdef DEBUG_MODE
#define dev_printk(lvl, x, f, arg...) usbSPIPrint(f, ##arg)
#define dev_dbg(x, f, arg...)  \
    do {                       \
        (void)(x);             \
        usbSPIPrint(f, ##arg); \
    } while (0)
#define dev_info(x, f, arg...) usbSPIPrint(f, ##arg)
#define dev_warn(x, f, arg...) usbSPIPrint(f, ##arg)
#define dev_err(x, f, arg...)  usbSPIPrint(f, ##arg)
#define pr_debug(f, arg...)    usbSPIPrint(f, ##arg)
#define usbprintk              usbSPIPrint
#endif

#ifndef DEBUG_MODE
#define dev_printk(lvl, x, f, arg...) \
    do {                              \
    } while (0)
#define dev_dbg(x, f, arg...) \
    do {                      \
        (void)x;              \
    } while (0) // printk(f, ## arg)
#define dev_info(x, f, arg...) \
    do {                       \
    } while (0)
#define dev_warn(x, f, arg...) \
    do {                       \
    } while (0)
#define dev_err(x, f, arg...) \
    do {                      \
    } while (0)
#define pr_debug(x, f, arg...) \
    do {                       \
    } while (0)
#define usbprintk(x, arg...) \
    do {                     \
    } while (0)
#endif


/*------------------------------------------------------------------------*/
/* Stuff from kernel */
/*------------------------------------------------------------------------*/

#include "asm/bitops.h"
#include "asm/errno.h"

/*------------------------------------------------------------------------*/
/* global variables */
/*------------------------------------------------------------------------*/

extern int jiffies;

/*------------------------------------------------------------------------*/
/* Function prototypes */
/*------------------------------------------------------------------------*/
void       usb_hcd_pci_remove(struct pci_dev *dev);

/* Never use wait_ms() in the USB code. It runs in interrupt context, where
 * wait_ms() may wait forever for the timer interrupt and reenters whatever
 * cromwellLoop() was doing (LwIP for example). */

#define udelay(x) wait_ms_blocking(x)

#define mdelay(x) wait_ms_blocking(1 + (x / 1000))

/*------------------------------------------------------------------------*/
/* Timer management */
/*------------------------------------------------------------------------*/

#define MAX_TIMERS 20
extern struct timer_list *main_timer_list[MAX_TIMERS];

static void __inline__ init_timer(struct timer_list *t) {
    INIT_LIST_HEAD(&t->timer_list);
    t->function = NULL;
    t->expires  = 0;
}

static void __inline__ add_timer(struct timer_list *t) {
    int n;
    for (n = 0; n < MAX_TIMERS; n++)
        if (main_timer_list[n] == 0) {
            main_timer_list[n] = t;
            break;
        }
}

static void __inline__ del_timer(struct timer_list *t) {
    int n;
    for (n = 0; n < MAX_TIMERS; n++)
        if (main_timer_list[n] == t) {
            main_timer_list[n] = 0;
            break;
        }
}
static void __inline__ mod_timer(struct timer_list *t, int ex) {
    del_timer(t);
    t->expires = ex;
    add_timer(t);
}

/*------------------------------------------------------------------------*/
/* Device driver and process related stuff */
/*------------------------------------------------------------------------*/

static void __inline__ schedule_work(void *p) {}

void           device_initialize(struct device *dev);

struct device *get_device(struct device *dev);

void           put_device(struct device *dev);

int            device_add(struct device *dev);

int            driver_register(struct device_driver *driver);

int            device_unregister(struct device *dev);


int            schedule_timeout(int x);

void           wake_up(void);

// cannot be mapped via macro due to collision with urb->complete
static void __inline__ complete(struct completion *p) {
    p->done++;
    wake_up();
}


/*------------------------------------------------------------------------*/
/* IRQ handling */
/*------------------------------------------------------------------------*/

int request_irq(unsigned int irq,
                int (*handler)(int, void *, struct pt_regs *),
                void *data);

int free_irq(int irq, void *p);


struct my_irqs {
    int (*handler)(int, void *, struct pt_regs *);
    int   irq;
    void *data;
};

#define MAX_IRQS 8

// Exported to top level

void handle_irqs(int irq);
void inc_jiffies(int);
void init_wrapper(void);
void do_all_timers(void);
