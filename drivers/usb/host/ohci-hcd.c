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
 *
 * This file is licenced under the GPL.
 */


#include "../core/hcd.h"
#include "linux/usb.h"
#include "string.h"

/* For initializing controller (mask in an HCFS mode too) */
#define OHCI_CONTROL_INIT \
    (OHCI_CTRL_CBSR & 0x3) | OHCI_CTRL_IE | OHCI_CTRL_PLE

static const char hcd_name[] = "ohci-hcd";

#include "ohci.h"

static inline void disable(struct ohci_hcd *ohci) {
    ohci->disabled  = 1;
    ohci->hcd.state = USB_STATE_HALT;
}

// Used by the next ones
#include "ohci-hub.c"

#include "ohci-dbg.c"
#include "ohci-mem.c"
#include "ohci-q.c"


/*
 * queue up an urb for anything except the root hub
 */
static int ohci_urb_enqueue(
    struct usb_hcd *hcd,
    struct urb     *urb) {
    struct ohci_hcd *ohci = hcd_to_ohci(hcd);
    struct ed       *ed;
    urb_priv_t      *urb_priv;
    unsigned int     pipe = urb->pipe;
    int              i, size = 0;
    int              retval = 0;


    /* every endpoint has a ed, locate and maybe (re)initialize it */
    if (!(ed = ed_get(ohci, urb->dev, pipe, urb->interval)))
        return -ENOMEM;

    /* for the private part of the URB we need the number of TDs (size) */
    switch (ed->type) {
    case PIPE_CONTROL:
        /* td_submit_urb() doesn't yet handle these */
        if (urb->transfer_buffer_length > 4096)
            return -EMSGSIZE;

        /* 1 TD for setup, 1 for ACK, plus ... */
        size = 2;
        /* FALLTHROUGH */
    // case PIPE_INTERRUPT:
    // case PIPE_BULK:
    default:
        /* one TD for every 4096 Bytes (can be upto 8K) */
        size += urb->transfer_buffer_length / 4096;
        /* ... and for any remaining bytes ... */
        if ((urb->transfer_buffer_length % 4096) != 0)
            size++;
        /* ... and an empty transfer needs one too */
        if (size == 0)
            size++;
        break;
    }

    /* allocate the private part of the URB */
    urb_priv = malloc(sizeof(urb_priv_t) + size * sizeof(struct td *));
    if (!urb_priv)
        return -ENOMEM;
    memset(urb_priv, 0, sizeof(urb_priv_t) + size * sizeof(struct td *));

    /* fill the private part of the URB */
    urb_priv->length = size;
    urb_priv->ed     = ed;

    /* allocate the TDs (deferring hash chain updates) */
    for (i = 0; i < size; i++) {
        urb_priv->td[i] = td_alloc(ohci);
        if (!urb_priv->td[i]) {
            urb_priv->length = i;
            urb_free_priv(ohci, urb_priv);
            return -ENOMEM;
        }
    }

    /* don't submit to a dead HC */
    if (ohci->disabled) {
        retval = -ENODEV;
        goto fail;
    }

    /* schedule the ed if needed */
    if (ed->state == ED_IDLE) {
        retval = ed_schedule(ohci, ed);
        if (retval < 0)
            goto fail;
    }

    /* fill the TDs and link them to the ed; and
     * enable that part of the schedule, if needed
     * and update count of queued periodic urbs
     */
    urb->hcpriv = urb_priv;
    td_submit_urb(ohci, urb);

fail:
    if (retval)
        urb_free_priv(ohci, urb_priv);
    return retval;
}

/*
 * decouple the URB from the HC queues (TDs, urb_priv); it's
 * already marked using urb->status.  reporting is always done
 * asynchronously, and we might be dealing with an urb that's
 * partially transferred, or an ED with other urbs being unlinked.
 */
static int ohci_urb_dequeue(struct usb_hcd *hcd, struct urb *urb) {
    struct ohci_hcd *ohci = hcd_to_ohci(hcd);


    if (!ohci->disabled) {
        urb_priv_t *urb_priv;

        /* Unless an IRQ completed the unlink while it was being
         * handed to us, flag it for unlink and giveback, and force
         * some upcoming INTR_SF to call finish_unlinks()
         */
        urb_priv = urb->hcpriv;
        if (urb_priv) {
            urb_priv->state = URB_DEL;
            if (urb_priv->ed->state == ED_OPER)
                start_urb_unlink(ohci, urb_priv->ed);
        }
    } else {
        /*
         * with HC dead, we won't respect hc queue pointers
         * any more ... just clean up every urb's memory.
         */
        if (urb->hcpriv) {
            finish_urb(ohci, urb);
        }
    }
    return 0;
}


/* frees config/altsetting state for endpoints,
 * including ED memory, dummy TD, and bulk/intr data toggle
 */

static void
ohci_endpoint_disable(struct usb_hcd *hcd, struct hcd_dev *dev, int ep) {
    struct ohci_hcd *ohci  = hcd_to_ohci(hcd);
    int              epnum = ep & USB_ENDPOINT_NUMBER_MASK;
    struct ed       *ed;

    /* ASSERT:  any requests/urbs are being unlinked */
    /* ASSERT:  nobody can be submitting urbs for this any more */

    epnum <<= 1;
    if (epnum != 0 && !(ep & USB_DIR_IN))
        epnum |= 1;

rescan:
    ed = dev->ep[epnum];
    if (!ed)
        goto done;

    if (!HCD_IS_RUNNING(ohci->hcd.state) || ohci->disabled) {
        ed->state = ED_IDLE;
        /* ohci_urb_dequeue() freed the TDs without taking them off this list */
        INIT_LIST_HEAD(&ed->td_list);
    }
    switch (ed->state) {
    case ED_UNLINK: /* wait for hw to finish? */
        usb_wait(1, NULL);
        goto rescan;
    case ED_IDLE: /* fully unlinked */
        if (list_empty(&ed->td_list)) {
            td_free(ohci, ed->dummy);
            ed_free(ohci, ed);
            break;
        }
        /* else FALL THROUGH */
    default:
        /* caller was supposed to have unlinked any requests;
         * that's not our job.  can't recover; must leak ed.
         */
        ohci_err(ohci, "ed %p (#%d) state %d%s\n",
                 ed, epnum, ed->state,
                 list_empty(&ed->td_list) ? "" : "(has tds)");
        td_free(ohci, ed->dummy);
        break;
    }
    dev->ep[epnum] = 0;
done:
    return;
}

/*-------------------------------------------------------------------------*
 * HC functions
 *-------------------------------------------------------------------------*/

/* reset the HC and BUS */

static int hc_reset(struct ohci_hcd *ohci) {
    unsigned int temp;
    unsigned int ints;
    unsigned int control;

    /* Disable HC interrupts */
    writel(OHCI_INTR_MIE, &ohci->regs->intrdisable);
    // acknowledge all pending interrupts
    ints = readl(&ohci->regs->intrstatus);
    writel(ints, &ohci->regs->intrstatus);

    if (readl(&ohci->regs->control) & OHCI_CTRL_IR) {
        // takeover without negotiation - there is noone to negotiate with
        control = readl(&ohci->regs->control) & ~OHCI_CTRL_IR;
        writel(control, &ohci->regs->control);
    }

    ohci_dbg(ohci, "USB HC reset_hc %s: ctrl = 0x%x ;\n",
             hcd_to_bus(&ohci->hcd)->bus_name,
             readl(&ohci->regs->control));

    /* Reset USB (needed by some controllers); RemoteWakeupConnected
     * saved if boot firmware (BIOS/SMM/...) told us it's connected
     */
    ohci->hc_control = readl(&ohci->regs->control);
    ohci->hc_control &= OHCI_CTRL_RWC; /* hcfs 0 = RESET */
    writel(ohci->hc_control, &ohci->regs->control);
    // flush those writes
    (void)readl(&ohci->regs->control);
    wait_ms_blocking(50);

    /* HC Reset requires max 10 us delay. It must be OPERATIONAL within 2 ms
     * after that, so don't wait for longer than needed. */
    writel(OHCI_HCR, &ohci->regs->cmdstatus);
    temp = 1000; /* ... allow extra time */
    while ((readl(&ohci->regs->cmdstatus) & OHCI_HCR) != 0) {
        if (--temp == 0) {
            ohci_err(ohci, "USB HC reset timed out!\n");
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
    writel(ohci->hc_control, &ohci->regs->control);
    // flush those writes
    (void)readl(&ohci->regs->control);

    return 0;
}


#define FI       0x2edf /* 12000 bits per frame (-1) */
#define LSTHRESH 0x628  /* lowspeed bit threshold */

/* Start an OHCI controller, set the BUS operational
 * enable interrupts
 * connect the virtual root hub
 */
static int hc_start(struct ohci_hcd *ohci) {
    unsigned int       mask, tmp;
    struct usb_device *udev;
    struct usb_bus    *bus;

    ohci->disabled = 1;

    /* Tell the controller where the control and bulk lists are
     * The lists are empty now. */
    writel(0, &ohci->regs->ed_controlhead);
    writel(0, &ohci->regs->ed_bulkhead);

    /* a reset clears this */
    writel((unsigned int)ohci->hcca_dma, &ohci->regs->hcca);

    /* force default fmInterval (we won't adjust it); init thresholds
     * for last FS and LS packets, reserve 90% for periodic.
     */
    writel((((6 * (FI - 210)) / 7) << 16) | FI, &ohci->regs->fminterval);
    writel(((9 * FI) / 10) & 0x3fff, &ohci->regs->periodicstart);
    writel(LSTHRESH, &ohci->regs->lsthresh);

    /* some OHCI implementations are finicky about how they init.
     * bogus values here mean not even enumeration could work.
     */
    if ((readl(&ohci->regs->fminterval) & 0x3fff0000) == 0 || !readl(&ohci->regs->periodicstart)) {
        ohci_err(ohci, "init err\n");
        return -EOVERFLOW;
    }

    /* start controller operations */
    ohci->hc_control &= OHCI_CTRL_RWC;
    ohci->hc_control |= OHCI_CONTROL_INIT | OHCI_USB_OPER;
    ohci->disabled = 0;
    writel(ohci->hc_control, &ohci->regs->control);

    /* Choose the interrupts we care about now, others later on demand */
    mask = OHCI_INTR_MIE | OHCI_INTR_UE | OHCI_INTR_WDH;
    writel(mask, &ohci->regs->intrstatus);
    writel(mask, &ohci->regs->intrenable);

    /* handle root hub init quirks ... */
    tmp = roothub_a(ohci);
    tmp &= ~(RH_A_PSM | RH_A_OCPM);
    /* hub power always on */
    tmp |= RH_A_NPS;
    writel(tmp, &ohci->regs->roothub.a);
    writel(RH_HS_LPSC, &ohci->regs->roothub.status);
    writel(0, &ohci->regs->roothub.b);
    // flush those writes
    (void)readl(&ohci->regs->control);

    // POTPGT delay is bits 24-31, in 2 ms units.
    wait_ms_blocking((roothub_a(ohci) >> 23) & 0x1fe);

    /* connect the virtual root hub */
    bus           = hcd_to_bus(&ohci->hcd);
    bus->root_hub = udev = usb_alloc_dev(NULL, bus);
    ohci->hcd.state      = USB_STATE_READY;
    if (!udev) {
        disable(ohci);
        ohci->hc_control &= ~OHCI_CTRL_HCFS;
        writel(ohci->hc_control, &ohci->regs->control);
        ohci_err(ohci, "out of mem");
        return -ENOMEM;
    }

    usb_connect(udev);
    udev->speed = USB_SPEED_FULL;
    if (usb_register_root_hub(udev) != 0) {
        usb_put_dev(udev);
        bus->root_hub = NULL;
        disable(ohci);
        ohci->hc_control &= ~OHCI_CTRL_HCFS;
        writel(ohci->hc_control, &ohci->regs->control);
        return -ENODEV;
    }
    return 0;
}


/* an interrupt happens */

static void ohci_irq(struct usb_hcd *hcd) {
    struct ohci_hcd  *ohci = hcd_to_ohci(hcd);
    struct ohci_regs *regs = ohci->regs;
    int               ints;

    /* we can eliminate a (slow) readl() if _only_ WDH caused this irq */
    if ((ohci->hcca->done_head != 0) && !(ohci->hcca->done_head & 0x01)) {
        ints = OHCI_INTR_WDH;

        /* the controller doesn't answer */
    } else if ((ints = readl(&regs->intrstatus)) == ~(unsigned int)0) {
        disable(ohci);
        ohci_dbg(ohci, "device removed!\n");
        return;

        /* interrupt for some other device? */
    } else if ((ints &= readl(&regs->intrenable)) == 0) {
        return;
    }

    if (ints & OHCI_INTR_UE) {
        disable(ohci);
        ohci_err(ohci, "OHCI Unrecoverable Error, disabled\n");
        ohci_dump(ohci, 1);
        hc_reset(ohci);
    }

    if (ints & OHCI_INTR_WDH) {
        writel(OHCI_INTR_WDH, &regs->intrdisable);
        dl_done_list(ohci, dl_reverse_done_list(ohci));
        writel(OHCI_INTR_WDH, &regs->intrenable);
    }

    /* handle any pending URB/ED unlinks, leaving INTR_SF enabled
     * when there's still unlinking to be done (next frame).
     */
    if (ohci->ed_rm_list)
        finish_unlinks(ohci, ohci->hcca->frame_no);
    if ((ints & OHCI_INTR_SF) != 0 && !ohci->ed_rm_list)
        writel(OHCI_INTR_SF, &regs->intrdisable);

    writel(ints, &regs->intrstatus);
    writel(OHCI_INTR_MIE, &regs->intrenable);
    // flush those writes
    (void)readl(&ohci->regs->control);
}


static void ohci_stop(struct usb_hcd *hcd) {
    struct ohci_hcd  *ohci = hcd_to_ohci(hcd);
    struct ohci_regs *regs = ohci->regs;
    int               ints;

    ohci_dbg(ohci, "stop %s controller%s\n",
             hcfs2string(ohci->hc_control & OHCI_CTRL_HCFS),
             ohci->disabled ? " (disabled)" : "");
    ohci_dump(ohci, 1);

    if (!ohci->disabled)
        hc_reset(ohci);

    // Disable all interrupts
    writel(OHCI_INTR_MIE, &regs->intrdisable);
    // acknowledge all pending interrupts
    ints = readl(&regs->intrstatus);
    writel(ints, &regs->intrstatus);
    // flush register writes
    (void)readl(&ohci->regs->control);

    if (ohci->hcca) {
        free(ohci->hcca);
        ohci->hcca     = NULL;
        ohci->hcca_dma = 0;
    }
}


static int ohci_start(struct usb_hcd *hcd) {
    struct ohci_hcd *ohci = hcd_to_ohci(hcd);

    ohci->regs            = hcd->regs; /* ohci_stop() needs it */

    /* It has to be aligned to 256 bytes, malloc() does that */
    ohci->hcca            = malloc(sizeof *ohci->hcca);
    if (!ohci->hcca) {
        return -ENOMEM;
    }

    memset(ohci->hcca, 0, sizeof(struct ohci_hcca));
    ohci->hcca_dma = dma_address(ohci->hcca);

    if (hc_reset(ohci) < 0) {
        ohci_stop(hcd);
        return -ENODEV;
    }

    if (hc_start(ohci) < 0) {
        ohci_err(ohci, "can't start\n");
        ohci_stop(hcd);
        return -EBUSY;
    }

#ifdef DEBUG
    ohci_dump(ohci, 1);
#endif
    return 0;
}

const struct hc_driver ohci_hc_driver = {
    .description      = hcd_name,

    /*
     * generic hardware linkage
     */
    .irq              = ohci_irq,

    /*
     * basic lifecycle operations
     */
    .start            = ohci_start,
    .stop             = ohci_stop,

    /*
     * memory lifecycle (except per-request)
     */
    .hcd_alloc        = ohci_hcd_alloc,
    .hcd_free         = ohci_hcd_free,

    /*
     * managing i/o requests and associated device resources
     */
    .urb_enqueue      = ohci_urb_enqueue,
    .urb_dequeue      = ohci_urb_dequeue,
    .endpoint_disable = ohci_endpoint_disable,

    /*
     * root hub support
     */
    .hub_status_data  = ohci_hub_status_data,
    .hub_control      = ohci_hub_control,
};
