/*
 * USB support for XBOX, based on Linux kernel source
 *
 * 2003-06-21 Georg Acher (georg@acher.org)
 *
 */

#include "../usb_wrapper.h"
#include "usbkey.h"
#include "usbstorage.h"

void                         subsys_usb_init(void);
void                         module_exit_usb_exit(void);

extern struct pci_device_id *module_table_pci_ids;

// straigth call...
int                          usb_hcd_pci_probe(struct pci_dev *dev, const struct pci_device_id *id);
void                         usb_hcd_pci_remove(struct pci_dev *dev);

void                         XPADInit(void);
void                         XPADRemove(void);
void                         XRemoteInit(void);
void                         XRemoteRemove(void);

extern int (*thread_handler)(void *);
int (*hub_thread_handler)(void *);

extern int     xpad_num;

struct pci_dev xx_ohci_dev = {
    .vendor    = 0,
    .device    = 0,
    .bus       = NULL,
    .irq       = 1, // currently not used...
    .slot_name = "OHCI",
    .dev       = {.name = "PCI", .dma_mask = 1},
    .base      = {0xfed00000},
};

/*
 * The stack is not reentrant: enumerating a device means waiting for transfers
 * and modifying lists shared with everything else. The USB interrupt must not
 * get in while the main loop is doing that.
 *
 * It is also set while USB is not running. An interrupt coming in after
 * BootStopUSB would otherwise use freed memory.
 */
static volatile bool usb_busy    = true;
static bool          usb_started = false;

#define USB_POLL_INTERVAL_MS 100

#define PIC1_MASK_PORT 0x21
#define PIC1_USB_IRQ   (1 << 1)

/* USB events happening in the meantime are kept pending by the PIC */
static unsigned char usb_enter(void) {
    unsigned char mask;

    usb_busy = true;
    mask     = IoInputByte(PIC1_MASK_PORT);
    IoOutputByte(PIC1_MASK_PORT, mask | PIC1_USB_IRQ);
    return mask;
}

static void usb_leave(unsigned char mask) {
    usb_busy = false;
    IoOutputByte(PIC1_MASK_PORT, mask);
}

/*
 * For drivers used by the main loop. Transfers can be done while it is locked,
 * but plugging and unplugging is only handled afterwards.
 */
bool USBLock(unsigned char *mask) {
    if (usb_busy) {
        return false;
    }

    *mask = usb_enter();
    return true;
}

void USBUnlock(unsigned char mask) {
    usb_leave(mask);
}

/* Completed transfers and root hub status only, this never waits */
static void usb_process_transfers(void) {
    inc_jiffies(1);
    do_all_timers();
    handle_irqs(-1);
}

/* Also handles devices being plugged and unplugged, which can take a while */
static void usb_process_events(void) {
    usb_process_transfers();
    hub_thread_handler(NULL);
}

void BootStartUSB(void) {
    const unsigned char mask = usb_enter();

    init_wrapper();
    subsys_usb_init();
    hub_thread_handler = thread_handler;
    usb_hcd_pci_probe(&xx_ohci_dev, module_table_pci_ids);

    XPADInit();
    XRemoteInit();
    UsbKeyBoardInit();
    UsbStorageInit();

    for (int n = 0; n < 30; n++) {
        usb_process_events();
        wait_ms_blocking(1);
    }

    usb_started = true;
    usb_leave(mask);
}

/* Called from the USB interrupt */
void USBGetEvents(void) {
    unsigned char mask;

    if (usb_busy) {
        return;
    }

    mask = usb_enter();
    usb_process_transfers();
    usb_leave(mask);
}

/* Called from the main loop. The controller only raises an interrupt when a
 * transfer completes, so a device plugged in while nothing else is active
 * would never be noticed by relying on interrupts alone. */
void USBPoll(void) {
    static unsigned int last_poll = 0;
    unsigned char       mask;

    if (usb_busy || getElapsedTimeSince(last_poll) < USB_POLL_INTERVAL_MS) {
        return;
    }

    last_poll = getMS();
    mask      = usb_enter();
    usb_process_events();
    usb_leave(mask);
}

void BootStopUSB(void) {
    unsigned char mask;

    if (!usb_started) {
        return;
    }
    usb_started = false;
    mask        = usb_enter();

    XPADRemove();
    XRemoteRemove();
    UsbKeyBoardRemove();
    UsbStorageRemove();

    for (int n = 0; n < 100; n++) {
        usb_process_events();
        wait_ms_blocking(1);
    }

    module_exit_usb_exit();
    usb_hcd_pci_remove(&xx_ohci_dev);

    /* usb_busy stays set, there is nothing left to process events for */
    IoOutputByte(PIC1_MASK_PORT, mask);
}
