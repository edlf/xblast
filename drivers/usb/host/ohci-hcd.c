// SPDX-License-Identifier: GPL-1.0-or-later

/*
 * OHCI HCD (Host Controller Driver) for USB.
 *
 * (C) Copyright 1999 Roman Weissgaerber <weissg@vienna.at>
 * (C) Copyright 2000-2002 David Brownell <dbrownell@users.sourceforge.net>
 *
 * [ Initialisation is based on Linus'  ]
 * [ uhci code and gregs ohci fragments ]
 * [ (C) Copyright 1999 Linus Torvalds  ]
 * [ (C) Copyright 1999 Gregory P. Smith]
 *
 *
 * OHCI is the main "non-Intel/VIA" standard for USB 1.1 host controller
 * interfaces (though some non-x86 Intel chips use it).  It supports
 * smarter hardware than UHCI.  A download link for the spec available
 * through the http://www.usb.org website.
 */


#include "../core/hcd.h"
#include "drivers/usb/core/usb.h"
#include "string.h"
#include <stdlib.h>

/* For initializing controller (mask in an HCFS mode too) */
#define OHCI_CONTROL_INIT \
    (OHCI_CTRL_CBSR & 0x3) | OHCI_CTRL_IE | OHCI_CTRL_PLE

#include "ohci.h"

/* It failed. usb_poll() does the rest. */
void ohci_disable(void) {
    ohci.disabled = 1;
    if (usb_hcd_is_running()) {
        usb_hcd.state = USB_HCD_DEAD;
    }
}

// Used by the next ones
#include "ohci-hub.c"

#include "ohci-dbg.c"
#include "ohci-mem.c"
#include "ohci-q.c"


/*
 * queue up an urb for anything except the root hub
 */
int ohci_urb_enqueue(struct urb* urb) {
    struct ed*  ed;
    urb_priv_t* urb_priv;
    uint32_t    pipe = urb->pipe;
    int         i, size = 0;
    int         retval = 0;


    /* every endpoint has a ed, locate and maybe (re)initialize it */
    if (!(ed = ed_get(urb->dev, pipe, urb->interval))) {
        return -ENOMEM;
    }

    /* for the private part of the URB we need the number of TDs (size) */
    switch (ed->type) {
    case PIPE_CONTROL:
        /* td_submit_urb() doesn't yet handle these */
        if (urb->transfer_buffer_length > 4096) {
            return -EMSGSIZE;
        }

        /* 1 TD for setup, 1 for ACK, plus ... */
        size = 2;
        /* FALLTHROUGH */
    // case PIPE_INTERRUPT:
    // case PIPE_BULK:
    default:
        /* one TD for every 4096 Bytes (can be upto 8K) */
        size += urb->transfer_buffer_length / 4096;
        /* ... and for any remaining bytes ... */
        if ((urb->transfer_buffer_length % 4096) != 0) {
            size++;
        }
        /* ... and an empty transfer needs one too */
        if (size == 0) {
            size++;
        }
        break;
    }

    /* allocate the private part of the URB */
    urb_priv = malloc(sizeof(urb_priv_t) + size * sizeof(struct td*));
    if (!urb_priv) {
        return -ENOMEM;
    }
    memset(urb_priv, 0, sizeof(urb_priv_t) + size * sizeof(struct td*));

    /* fill the private part of the URB */
    urb_priv->length = size;
    urb_priv->ed     = ed;

    /* allocate the TDs (deferring hash chain updates) */
    for (i = 0; i < size; i++) {
        urb_priv->td[i] = td_alloc();
        if (!urb_priv->td[i]) {
            urb_priv->length = i;
            urb_free_priv(urb_priv);
            return -ENOMEM;
        }
    }

    /* don't submit to a dead HC */
    if (ohci.disabled) {
        retval = -ENODEV;
        goto fail;
    }

    /* schedule the ed if needed */
    if (ed->state == ED_IDLE) {
        retval = ed_schedule(ed);
        if (retval < 0) {
            goto fail;
        }
    }

    /* fill the TDs and link them to the ed; and
     * enable that part of the schedule, if needed
     * and update count of queued periodic urbs
     */
    urb->hcpriv = urb_priv;
    td_submit_urb(urb);

fail:
    if (retval) {
        urb_free_priv(urb_priv);
    }
    return retval;
}

/*
 * decouple the URB from the HC queues (TDs, urb_priv); it's
 * already marked using urb->status.  reporting is always done
 * asynchronously, and we might be dealing with an urb that's
 * partially transferred, or an ED with other urbs being unlinked.
 */
void ohci_urb_dequeue(struct urb* urb) {
    if (!ohci.disabled) {
        urb_priv_t* urb_priv;

        /* Unless an IRQ completed the unlink while it was being
         * handed to us, flag it for unlink and giveback, and force
         * some upcoming INTR_SF to call ohci_finish_unlinks()
         */
        urb_priv = urb->hcpriv;
        if (urb_priv) {
            urb_priv->state = URB_DEL;
            if (urb_priv->ed->state == ED_OPER) {
                start_urb_unlink(urb_priv->ed);
            }
        }
    } else {
        /*
         * with HC dead, we won't respect hc queue pointers
         * any more ... just clean up every urb's memory.
         */
        if (urb->hcpriv) {
            finish_urb(urb);
        }
    }
}


/* frees config/altsetting state for endpoints,
 * including ED memory, dummy TD, and bulk/intr data toggle
 */

void ohci_endpoint_disable(struct usb_device* dev, int ep) {
    int        epnum  = ep & USB_ENDPOINT_NUMBER_MASK;
    int        waited = 0;
    struct ed* ed;

    /* ASSERT:  any requests/urbs are being unlinked */
    /* ASSERT:  nobody can be submitting urbs for this any more */

    epnum <<= 1;
    if (epnum != 0 && !(ep & USB_DIR_IN)) {
        epnum |= 1;
    }

rescan:
    ed = dev->ep[epnum];
    if (!ed) {
        return;
    }

    if (!usb_hcd_is_running() || ohci.disabled) {
        ed->state = ED_IDLE;
        /* ohci_urb_dequeue() freed the TDs without taking them off this list */
        INIT_LIST_HEAD(&ed->td_list);
    }
    switch (ed->state) {
    case ED_UNLINK: /* wait for hw to finish? */
        if (++waited == USB_HCD_UNLINK_TIMEOUT) {
            ohci_disable();
        }
        usb_hcd_wait(1, NULL);
        goto rescan;
    case ED_IDLE: /* fully unlinked */
        if (list_empty(&ed->td_list)) {
            /* It may have left the schedule just now. The controller can go on
             * from there until the next frame. */
            if (!ohci.disabled) {
                usb_hcd_wait(2, NULL);
            }
            td_free(ed->dummy);
            ed_free(ed);
            break;
        }
        /* else FALL THROUGH */
    default:
        /* caller was supposed to have unlinked any requests;
         * that's not our job.  can't recover; must leak ed.
         */
        usbprintk("ed %p (#%d) state %d%s\n",
                  ed, epnum, ed->state,
                  list_empty(&ed->td_list) ? "" : "(has tds)");
        td_free(ed->dummy);
        break;
    }
    dev->ep[epnum] = 0;
}

/*-------------------------------------------------------------------------*
 * HC functions
 *-------------------------------------------------------------------------*/

/* reset the HC and BUS */

static int hc_reset(void) {
    uint32_t temp;
    uint32_t ints;
    uint32_t control;

    /* Disable HC interrupts */
    writel(OHCI_INTR_MIE, &OHCI_REGS->intrdisable);
    // acknowledge all pending interrupts
    ints = readl(&OHCI_REGS->intrstatus);
    writel(ints, &OHCI_REGS->intrstatus);

    if (readl(&OHCI_REGS->control) & OHCI_CTRL_IR) {
        // takeover without negotiation - there is noone to negotiate with
        control = readl(&OHCI_REGS->control) & ~OHCI_CTRL_IR;
        writel(control, &OHCI_REGS->control);
    }

    usbprintk("USB HC reset_hc: ctrl = 0x%x ;\n",
              readl(&OHCI_REGS->control));

    /* Reset USB (needed by some controllers); RemoteWakeupConnected
     * saved if boot firmware (BIOS/SMM/...) told us it's connected
     */
    ohci.hc_control = readl(&OHCI_REGS->control);
    ohci.hc_control &= OHCI_CTRL_RWC; /* hcfs 0 = RESET */
    writel(ohci.hc_control, &OHCI_REGS->control);
    // flush those writes
    (void)readl(&OHCI_REGS->control);
    wait_ms_blocking(50);

    /* HC Reset requires max 10 us delay. It must be OPERATIONAL within 2 ms
     * after that, so don't wait for longer than needed. */
    writel(OHCI_HCR, &OHCI_REGS->cmdstatus);
    temp = 1000; /* ... allow extra time */
    while ((readl(&OHCI_REGS->cmdstatus) & OHCI_HCR) != 0) {
        if (--temp == 0) {
            usbprintk("USB HC reset timed out!\n");
            return -1;
        }
        wait_us_blocking(1);
    }

    /* now we're in the SUSPEND state ... must go OPERATIONAL
     * within 2msec else HC enters RESUME
     *
     * ... but some hardware won't init fmInterval "by the book"
     * (SiS, OPTi ...), so reset again instead.  SiS doesn't need
     * this if we write fmInterval after we're OPERATIONAL.
     */
    writel(ohci.hc_control, &OHCI_REGS->control);
    // flush those writes
    (void)readl(&OHCI_REGS->control);

    return 0;
}


#define FI       0x2edf /* 12000 bits per frame (-1) */
#define LSTHRESH 0x628  /* lowspeed bit threshold */

/* Start an OHCI controller, set the BUS operational
 * enable interrupts
 * connect the virtual root hub
 */
static int hc_start(void) {
    uint32_t           mask, tmp;
    struct usb_device* udev;

    ohci.disabled = 1;

    /* Tell the controller where the control and bulk lists are
     * The lists are empty now. */
    writel(0, &OHCI_REGS->ed_controlhead);
    writel(0, &OHCI_REGS->ed_bulkhead);

    /* a reset clears this */
    writel(dma_address(ohci.hcca), &OHCI_REGS->hcca);

    /* force default fmInterval (we won't adjust it); init thresholds
     * for last FS and LS packets, reserve 90% for periodic.
     */
    writel((((6 * (FI - 210)) / 7) << 16) | FI, &OHCI_REGS->fminterval);
    writel(((9 * FI) / 10) & 0x3fff, &OHCI_REGS->periodicstart);
    writel(LSTHRESH, &OHCI_REGS->lsthresh);

    /* some OHCI implementations are finicky about how they init.
     * bogus values here mean not even enumeration could work.
     */
    if ((readl(&OHCI_REGS->fminterval) & 0x3fff0000) == 0 || !readl(&OHCI_REGS->periodicstart)) {
        usbprintk("the registers can't be set\n");
        return -EOVERFLOW;
    }

    /* start controller operations */
    ohci.hc_control &= OHCI_CTRL_RWC;
    ohci.hc_control |= OHCI_CONTROL_INIT | OHCI_USB_OPER;
    ohci.disabled = 0;
    writel(ohci.hc_control, &OHCI_REGS->control);

    /* Choose the interrupts we care about now, others later on demand */
    mask = OHCI_INTR_MIE | OHCI_INTR_UE | OHCI_INTR_WDH;
    writel(mask, &OHCI_REGS->intrstatus);
    writel(mask, &OHCI_REGS->intrenable);

    /* handle root hub init quirks ... */
    tmp = roothub_a();
    tmp &= ~(RH_A_PSM | RH_A_OCPM);
    /* hub power always on */
    tmp |= RH_A_NPS;
    writel(tmp, &OHCI_REGS->roothub.a);
    writel(RH_HS_LPSC, &OHCI_REGS->roothub.status);
    writel(0, &OHCI_REGS->roothub.b);
    // flush those writes
    (void)readl(&OHCI_REGS->control);

    // POTPGT delay is bits 24-31, in 2 ms units.
    wait_ms_blocking((roothub_a() >> 23) & 0x1fe);

    /* connect the virtual root hub */
    usb_hcd.root_hub = udev = usb_alloc_dev(NULL);
    usb_hcd.state           = USB_HCD_RUNNING;
    if (!udev) {
        ohci_disable();
        ohci.hc_control &= ~OHCI_CTRL_HCFS;
        writel(ohci.hc_control, &OHCI_REGS->control);
        usbprintk("out of memory\n");
        return -ENOMEM;
    }

    usb_choose_address(udev);
    udev->speed = USB_SPEED_FULL;
    udev->state = USB_STATE_DEFAULT;
    if (usb_new_device(udev) != 0) {
        usbprintk("can't register the root hub\n");
        usb_free_dev(udev);
        usb_hcd.root_hub = NULL;
        ohci_disable();
        ohci.hc_control &= ~OHCI_CTRL_HCFS;
        writel(ohci.hc_control, &OHCI_REGS->control);
        return -ENODEV;
    }
    return 0;
}


/* Completed transfers and errors. For the interrupt, and to look for them without it. */
void ohci_handle_events(void) {
    int ints;

    /* we can eliminate a (slow) readl() if _only_ WDH caused this irq */
    if ((ohci.hcca->done_head != 0) && !(ohci.hcca->done_head & 0x01)) {
        ints = OHCI_INTR_WDH;

        /* the controller doesn't answer */
    } else if ((ints = readl(&OHCI_REGS->intrstatus)) == ~(uint32_t)0) {
        ohci_disable();
        usbprintk("device removed!\n");
        return;

        /* interrupt for some other device? */
    } else if ((ints &= readl(&OHCI_REGS->intrenable)) == 0) {
        return;
    }

    if (ints & OHCI_INTR_UE) {
        ohci_disable();
        usbprintk("OHCI Unrecoverable Error, disabled\n");
        ohci_dump();
        hc_reset();
    }

    if (ints & OHCI_INTR_WDH) {
        writel(OHCI_INTR_WDH, &OHCI_REGS->intrdisable);
        dl_done_list(dl_reverse_done_list());
        writel(OHCI_INTR_WDH, &OHCI_REGS->intrenable);
    }

    /* handle any pending URB/ED unlinks, leaving INTR_SF enabled
     * when there's still unlinking to be done (next frame).
     */
    if (ohci.ed_rm_list) {
        ohci_finish_unlinks();
    }
    if ((ints & OHCI_INTR_SF) != 0 && !ohci.ed_rm_list) {
        writel(OHCI_INTR_SF, &OHCI_REGS->intrdisable);
    }

    writel(ints, &OHCI_REGS->intrstatus);
    writel(OHCI_INTR_MIE, &OHCI_REGS->intrenable);
    // flush those writes
    (void)readl(&OHCI_REGS->control);
}


void ohci_stop(void) {
    int ints;

    usbprintk("stop %s controller%s\n",
              hcfs2string(ohci.hc_control & OHCI_CTRL_HCFS),
              ohci.disabled ? " (disabled)" : "");
    ohci_dump();

    if (!ohci.disabled) {
        hc_reset();
    }

    // Disable all interrupts
    writel(OHCI_INTR_MIE, &OHCI_REGS->intrdisable);
    // acknowledge all pending interrupts
    ints = readl(&OHCI_REGS->intrstatus);
    writel(ints, &OHCI_REGS->intrstatus);
    // flush register writes
    (void)readl(&OHCI_REGS->control);

    if (ohci.hcca) {
        free(ohci.hcca);
        ohci.hcca = NULL;
    }
}


int ohci_start(void) {
    memset(&ohci, 0, sizeof(ohci));

    /* It has to be aligned to 256 bytes, malloc() does that */
    ohci.hcca = malloc(sizeof *ohci.hcca);
    if (!ohci.hcca) {
        return -ENOMEM;
    }

    memset(ohci.hcca, 0, sizeof(struct ohci_hcca));

    if (hc_reset() < 0) {
        ohci_stop();
        return -ENODEV;
    }

    if (hc_start() < 0) {
        usbprintk("can't start\n");
        ohci_stop();
        return -EBUSY;
    }

    ohci_dump();
    return 0;
}
