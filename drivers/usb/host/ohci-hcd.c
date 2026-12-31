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

#include "ohci.h"
#include "string.h"
#include <stdlib.h>

struct ohci ohci;

#define FI       0x2edf /* 12000 bits per frame (-1) */
#define LSTHRESH 0x628  /* lowspeed bit threshold */

/* It failed. usb_poll() does the rest. */
void ohci_disable(void) {
    ohci.disabled = true;
    if (usb_hcd_is_running()) {
        usb_hcd.state = USB_HCD_DEAD;
    }
}

/*-------------------------------------------------------------------------*
 * Transfers
 *-------------------------------------------------------------------------*/

static int count_tds(int type, int length) {
    const int data_tds = (length + TD_MAX_LENGTH - 1) / TD_MAX_LENGTH;

    if (type == PIPE_CONTROL) {
        return data_tds + 2; /* setup and status */
    }
    return data_tds > 0 ? data_tds : 1; /* an empty transfer needs one too */
}

/* The private part of an urb, with all of its TDs. NULL if there isn't enough memory. */
static struct urb_priv* urb_alloc_priv(struct ed* ed, int length) {
    struct urb_priv* urb_priv = calloc(1, sizeof(*urb_priv) + length * sizeof(struct td*));

    if (!urb_priv) {
        return NULL;
    }

    urb_priv->ed = ed;
    for (int i = 0; i < length; i++) {
        urb_priv->td[i] = td_alloc();
        if (!urb_priv->td[i]) {
            urb_free_priv(urb_priv);
            return NULL;
        }
        urb_priv->length++;
    }
    return urb_priv;
}

/*
 * queue up an urb for anything except the root hub
 */
int ohci_urb_enqueue(struct urb* urb) {
    /* every endpoint has a ed, locate and maybe (re)initialize it */
    struct ed* const ed = ed_get(urb->dev, urb->pipe, urb->interval);
    struct urb_priv* urb_priv;
    int              result = 0;

    if (!ed) {
        return -ENOMEM;
    }
    /* td_submit_urb() doesn't yet handle these */
    if (ed->type == PIPE_CONTROL && urb->transfer_buffer_length > TD_MAX_LENGTH) {
        return -EMSGSIZE;
    }

    urb_priv = urb_alloc_priv(ed, count_tds(ed->type, urb->transfer_buffer_length));
    if (!urb_priv) {
        return -ENOMEM;
    }

    if (ohci.disabled) {
        result = -ENODEV; /* don't submit to a dead HC */
    } else if (ed->state == ED_IDLE) {
        result = ed_schedule(ed);
    }
    if (result < 0) {
        urb_free_priv(urb_priv);
        return result;
    }

    urb->hcpriv = urb_priv;
    td_submit_urb(urb);
    return 0;
}

/*
 * decouple the URB from the HC queues (TDs, urb_priv); it's
 * already marked using urb->status.  reporting is always done
 * asynchronously, and we might be dealing with an urb that's
 * partially transferred, or an ED with other urbs being unlinked.
 */
void ohci_urb_dequeue(struct urb* urb) {
    struct urb_priv* const urb_priv = urb->hcpriv;

    if (!urb_priv) {
        return; /* It was completed in the meantime */
    }

    if (ohci.disabled) {
        /*
         * with HC dead, we won't respect hc queue pointers
         * any more ... just clean up every urb's memory.
         */
        finish_urb(urb);
        return;
    }

    /* ohci_finish_unlinks() does the rest, in the next frame */
    urb_priv->is_cancelled = true;
    if (urb_priv->ed->state == ED_OPER) {
        start_urb_unlink(urb_priv->ed);
    }
}

static bool is_controller_working(void) {
    return usb_hcd_is_running() && !ohci.disabled;
}

/* frees config/altsetting state for endpoints,
 * including ED memory, dummy TD, and bulk/intr data toggle
 */
void ohci_endpoint_disable(struct usb_device* dev, int endpoint) {
    const int   number = endpoint & USB_ENDPOINT_NUMBER_MASK;
    const bool  is_out = number != 0 && usb_endpoint_out(endpoint);
    struct ed** entry  = &dev->ep[number << 1 | is_out];
    struct ed*  ed;

    /* ASSERT:  any requests/urbs are being unlinked */
    /* ASSERT:  nobody can be submitting urbs for this any more */

    /* wait for hw to finish? */
    for (int waited = 1; *entry && (*entry)->state == ED_UNLINK && is_controller_working(); waited++) {
        if (waited == USB_HCD_UNLINK_TIMEOUT) {
            ohci_disable();
        }
        usb_hcd_wait(1, NULL);
    }

    ed = *entry;
    if (!ed) {
        return;
    }
    if (!is_controller_working()) {
        ed->state = ED_IDLE;
        /* ohci_urb_dequeue() freed the TDs without taking them off this list */
        INIT_LIST_HEAD(&ed->td_list);
    }

    if (ed->state == ED_IDLE && list_empty(&ed->td_list)) {
        /* It may have left the schedule just now. The controller can go on
         * from there until the next frame. */
        if (!ohci.disabled) {
            usb_hcd_wait(2, NULL);
        }
        td_free(ed->dummy);
        ed_free(ed);
    } else {
        /* caller was supposed to have unlinked any requests;
         * that's not our job.  can't recover; must leak ed.
         */
        usbprintk("ed %p (endpoint 0x%x) state %d%s\n", ed, endpoint, ed->state,
                  list_empty(&ed->td_list) ? "" : " (has tds)");
        td_free(ed->dummy);
    }
    *entry = NULL;
}

/*-------------------------------------------------------------------------*
 * HC functions
 *-------------------------------------------------------------------------*/

static void disable_interrupts(void) {
    writel(OHCI_INTR_MIE, &OHCI_REGS->intrdisable);
    /* acknowledge all pending interrupts */
    writel(readl(&OHCI_REGS->intrstatus), &OHCI_REGS->intrstatus);
}

/* reset the HC and BUS */
static int hc_reset(void) {
    int tries = 0;

    disable_interrupts();

    if (readl(&OHCI_REGS->control) & OHCI_CTRL_IR) {
        /* takeover without negotiation - there is noone to negotiate with */
        writel(readl(&OHCI_REGS->control) & ~OHCI_CTRL_IR, &OHCI_REGS->control);
    }

    usbprintk("control = 0x%x\n", readl(&OHCI_REGS->control));

    /* Reset USB (needed by some controllers); RemoteWakeupConnected
     * saved if boot firmware (BIOS/SMM/...) told us it's connected
     */
    ohci.hc_control = (readl(&OHCI_REGS->control) & OHCI_CTRL_RWC) | OHCI_USB_RESET;
    writel(ohci.hc_control, &OHCI_REGS->control);
    flush_writes();
    wait_ms_blocking(50);

    /* HC Reset requires max 10 us delay. It must be OPERATIONAL within 2 ms
     * after that, so don't wait for longer than needed. */
    writel(OHCI_HCR, &OHCI_REGS->cmdstatus);
    while (readl(&OHCI_REGS->cmdstatus) & OHCI_HCR) {
        tries++;
        if (tries == 1000) { /* ... allow extra time */
            usbprintk("reset timed out!\n");
            return -ETIMEDOUT;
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
    flush_writes();
    return 0;
}

/* Also gives power to the ports, and waits until they have it */
static void init_root_hub_registers(void) {
    const uint32_t a = roothub_a() & ~(RH_A_PSM | RH_A_OCPM);

    writel(a | RH_A_NPS, &OHCI_REGS->roothub.a); /* hub power always on */
    writel(RH_HS_LPSC, &OHCI_REGS->roothub.status);
    writel(0, &OHCI_REGS->roothub.b);
    flush_writes();

    wait_ms_blocking(((roothub_a() & RH_A_POTPGT) >> 24) * 2);
}

/* Start an OHCI controller, set the BUS operational
 * enable interrupts
 */
static int hc_start(void) {
    const uint32_t events = OHCI_INTR_MIE | OHCI_INTR_UE | OHCI_INTR_WDH;

    ohci.disabled         = true;

    /* Tell the controller where the control and bulk lists are
     * The lists are empty now. */
    writel(0, ohci.control_list.head);
    writel(0, ohci.bulk_list.head);

    /* a reset clears this */
    writel(dma_address(ohci.hcca), &OHCI_REGS->hcca);

    /* force default fmInterval (we won't adjust it); init thresholds
     * for last FS and LS packets, reserve 90% for periodic.
     */
    writel((6 * (FI - 210) / 7) << 16 | FI, &OHCI_REGS->fminterval);
    writel(9 * FI / 10, &OHCI_REGS->periodicstart);
    writel(LSTHRESH, &OHCI_REGS->lsthresh);

    /* some OHCI implementations are finicky about how they init.
     * bogus values here mean not even enumeration could work.
     */
    if ((readl(&OHCI_REGS->fminterval) & 0x3fff0000) == 0 || readl(&OHCI_REGS->periodicstart) == 0) {
        usbprintk("the registers can't be set\n");
        return -EOVERFLOW;
    }

    /* start controller operations. The control and bulk lists are enabled once there's something in them. */
    ohci.hc_control |= OHCI_CTRL_CBSR | OHCI_CTRL_IE | OHCI_CTRL_PLE | OHCI_USB_OPER;
    ohci.disabled = false;
    writel(ohci.hc_control, &OHCI_REGS->control);

    /* Choose the interrupts we care about now, others later on demand */
    writel(events, &OHCI_REGS->intrstatus);
    writel(events, &OHCI_REGS->intrenable);

    init_root_hub_registers();
    return 0;
}

/* connect the virtual root hub */
static int connect_root_hub(void) {
    struct usb_device* const hub = usb_alloc_dev(NULL);
    int                      result;

    usb_hcd.root_hub = hub;
    usb_hcd.state    = USB_HCD_RUNNING;
    if (!hub) {
        usbprintk("out of memory\n");
        return -ENOMEM;
    }

    usb_choose_address(hub);
    hub->speed = USB_SPEED_FULL;
    hub->state = USB_STATE_DEFAULT;
    result     = usb_new_device(hub);
    if (result < 0) {
        usbprintk("can't register the root hub\n");
        usb_free_dev(hub);
        usb_hcd.root_hub = NULL;
    }
    return result;
}

/* What the controller has done since the last time, 0 if nothing */
static uint32_t read_events(void) {
    uint32_t events;

    /* we can eliminate a (slow) readl() if _only_ WDH caused this irq. Otherwise the lowest bit is set. */
    if (ohci.hcca->done_head != 0 && (ohci.hcca->done_head & 1) == 0) {
        return OHCI_INTR_WDH;
    }

    events = readl(&OHCI_REGS->intrstatus);
    if (events == NO_ANSWER) {
        ohci_disable();
        usbprintk("device removed!\n");
        return 0;
    }
    return events & readl(&OHCI_REGS->intrenable);
}

/* Completed transfers and errors. For the interrupt, and to look for them without it. */
void ohci_handle_events(void) {
    const uint32_t events = read_events();

    if (events == 0) {
        return;
    }

    if (events & OHCI_INTR_UE) {
        ohci_disable();
        usbprintk("OHCI Unrecoverable Error, disabled\n");
        ohci_dump();
        hc_reset();
    }

    if (events & OHCI_INTR_WDH) {
        writel(OHCI_INTR_WDH, &OHCI_REGS->intrdisable);
        handle_done_list();
        writel(OHCI_INTR_WDH, &OHCI_REGS->intrenable);
    }

    /* handle any pending URB/ED unlinks, leaving INTR_SF enabled
     * when there's still unlinking to be done (next frame).
     */
    if (ohci.ed_rm_list) {
        ohci_finish_unlinks();
    }
    if ((events & OHCI_INTR_SF) && !ohci.ed_rm_list) {
        writel(OHCI_INTR_SF, &OHCI_REGS->intrdisable);
    }

    writel(events, &OHCI_REGS->intrstatus);
    writel(OHCI_INTR_MIE, &OHCI_REGS->intrenable);
    flush_writes();
}

void ohci_stop(void) {
    usbprintk("stop %s controller%s\n",
              hcfs2string(ohci.hc_control & OHCI_CTRL_HCFS),
              ohci.disabled ? " (disabled)" : "");
    ohci_dump();

    if (!ohci.disabled) {
        hc_reset();
    }
    disable_interrupts();
    flush_writes();

    free(ohci.hcca);
    ohci.hcca = NULL;
}

int ohci_start(void) {
    int result;

    memset(&ohci, 0, sizeof(ohci));
    ohci.control_list.head    = &OHCI_REGS->ed_controlhead;
    ohci.control_list.current = &OHCI_REGS->ed_controlcurrent;
    ohci.control_list.enable  = OHCI_CTRL_CLE;
    ohci.control_list.filled  = OHCI_CLF;
    ohci.bulk_list.head       = &OHCI_REGS->ed_bulkhead;
    ohci.bulk_list.current    = &OHCI_REGS->ed_bulkcurrent;
    ohci.bulk_list.enable     = OHCI_CTRL_BLE;
    ohci.bulk_list.filled     = OHCI_BLF;

    /* It has to be aligned to 256 bytes, calloc() does that */
    ohci.hcca                 = calloc(1, sizeof(*ohci.hcca));
    if (!ohci.hcca) {
        return -ENOMEM;
    }

    result = hc_reset();
    if (result == 0) {
        result = hc_start();
    }
    if (result == 0) {
        result = connect_root_hub();
        if (result < 0) {
            /* The rest of the controller works, so it has to be told to stop */
            ohci_disable();
            ohci.hc_control &= ~OHCI_CTRL_HCFS;
            writel(ohci.hc_control, &OHCI_REGS->control);
        }
    }
    if (result < 0) {
        usbprintk("can't start (%d)\n", result);
        ohci_stop();
        return result;
    }

    ohci_dump();
    return 0;
}
