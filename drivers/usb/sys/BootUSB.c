/*
 * USB support for XBOX, based on Linux kernel source
 *
 * 2003-06-21 Georg Acher (georg@acher.org)
 *
 */

#include "BootUSB.h"
#include "../core/hcd.h"
#include "drivers/usb/core/usb.h"
#include "ioports.h"
#include "usbkey.h"
#include "usbstorage.h"
#include <limits.h>

int  usb_init(void);
void usb_hub_events(void);
void usb_restart_stalled(void);

void XPADInit(void);
void XRemoteInit(void);

#define USB_POLL_INTERVAL_MS 100

/* How long the main loop can be held up at once */
#define USB_SLICE_MS 5
/* Same at boot, so gamepads are ready before going on. A device that doesn't answer isn't worth waiting for. */
#define USB_BOOT_MS 3000

#ifndef USB_STACK_SIZE
#define USB_STACK_SIZE 16384
#endif

#define PIC1_MASK_PORT 0x21
#define PIC1_USB_IRQ   (1 << 1)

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
    usb_poll();
}

/*
 * Devices being plugged and unplugged, and stalled endpoints, take a while: up
 * to many seconds if a device doesn't answer. That can't hold up the menus, so
 * it runs on its own stack. When it has to wait it switches back to the main
 * loop, which later switches to it again to go on from there.
 *
 * Drivers used by the main loop, like the one for storage, can do transfers in
 * the meantime. To the code on this stack that's only a longer wait, and
 * nothing is unplugged before the main loop switches to it again.
 */
static unsigned char                         usb_stack[USB_STACK_SIZE] __attribute__((aligned(16)));
static unsigned int                         *usb_other_stack __attribute__((used)); /* The one that isn't in use */
static bool                                  usb_on_stack;                          /* usb_stack is in use */
static bool                                  usb_has_events;                        /* It isn't done yet */
static int                                   usb_slice;                             /* Milliseconds left until it has to switch back */

static void __attribute__((naked, noinline)) usb_switch_stack(void) {
    /* The registers that functions have to preserve, everything else is saved by the caller */
    __asm__("pushl %ebp\n"
            "pushl %ebx\n"
            "pushl %esi\n"
            "pushl %edi\n"
            "xchgl %esp, usb_other_stack\n"
            "popl %edi\n"
            "popl %esi\n"
            "popl %ebx\n"
            "popl %ebp\n"
            "ret\n");
}

static void usb_events_loop(void) {
    for (;;) {
        usb_process_transfers();
        usb_hub_events();
        usb_restart_stalled(); /* After that one, so not for devices that are gone */
        usb_has_events = false;
        usb_switch_stack();
    }
}

static void usb_init_stack(void) {
    usb_other_stack    = (unsigned int *)&usb_stack[USB_STACK_SIZE] - 6;
    usb_other_stack[4] = (unsigned int)usb_events_loop; /* After the registers. It never returns. */
    usb_other_stack[5] = 0;
    usb_has_events     = false;
}

/* Goes on for some time with the events, or looks for new ones */
static void usb_process_events(int slice) {
    usb_slice      = slice;
    usb_has_events = true;
    usb_on_stack   = true;
    usb_switch_stack();
    usb_on_stack = false;
}

/* Only the code on usb_stack can let the main loop go on. A short pause isn't
 * worth it as long as there is time left. */
int usb_pause(bool is_long) {
    unsigned int start;

    if (!usb_on_stack || (usb_slice > 0 && (!is_long || usb_slice > USB_SLICE_MS))) {
        /* Never wait_ms(), that one runs the main loop from here */
        wait_ms_blocking(1);
        usb_slice--;
        return 1;
    }

    start = getMS();
    usb_switch_stack();
    return getElapsedTimeSince(start);
}

void BootStartUSB(void) {
    const unsigned char mask = usb_enter();

    usb_init();
    usb_hcd_start();

    XPADInit();
    XRemoteInit();
    UsbKeyBoardInit();
    UsbStorageInit();

    usb_init_stack();
    usb_slice = USB_BOOT_MS;
    for (int n = 0; n < 30 && !usb_has_events; n++) {
        usb_process_events(usb_slice);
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

    if (usb_busy || (!usb_has_events && getElapsedTimeSince(last_poll) < USB_POLL_INTERVAL_MS)) {
        return;
    }

    last_poll = getMS();
    mask      = usb_enter();
    usb_process_events(USB_SLICE_MS);
    usb_leave(mask);
}

void BootStopUSB(void) {
    unsigned char mask;

    if (!usb_started) {
        return;
    }
    usb_started = false;
    mask        = usb_enter();

    /* What was going on fails now, but it has to clean up */
    usb_hcd_cancel();
    if (usb_has_events) {
        usb_process_events(INT_MAX);
    }
    usb_hcd_stop();

    /* usb_busy stays set, there is nothing left to process events for */
    IoOutputByte(PIC1_MASK_PORT, mask);
}
