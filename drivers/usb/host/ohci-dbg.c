/*
 * OHCI HCD (Host Controller Driver) for USB.
 *
 * (C) Copyright 1999 Roman Weissgaerber <weissg@vienna.at>
 * (C) Copyright 2000-2002 David Brownell <dbrownell@users.sourceforge.net>
 *
 * This file is licenced under the GPL.
 */


// #define DEBUG

#ifdef DEBUG

#define edstring(ed_type) ({ char *temp; \
    switch (ed_type) { \
    case PIPE_CONTROL:    temp = "ctrl"; break; \
    case PIPE_BULK:        temp = "bulk"; break; \
    case PIPE_INTERRUPT:    temp = "intr"; break; \
    default:         temp = "?"; break; \
    }; temp; })
#define pipestring(pipe)  edstring(usb_pipetype(pipe))

/* debug| print the main components of an URB
 * small: 0) header + data packets 1) just header
 */
static void __attribute__((unused))
urb_print(struct urb *urb, char *str, int small) {
    unsigned int pipe = urb->pipe;

    if (!urb->dev || !urb->dev->bus) {
        dbg("%s URB: no dev\n", str);
        return;
    }

    if (urb->status != 0)
        dbg("%s %p dev=%d ep=%d%s-%s flags=%x len=%d/%d stat=%d\n",
            str,
            urb,
            usb_pipedevice(pipe),
            usb_pipeendpoint(pipe),
            usb_pipeout(pipe) ? "out" : "in",
            pipestring(pipe),
            urb->transfer_flags,
            urb->actual_length,
            urb->transfer_buffer_length,
            urb->status);
}

#define ohci_dbg_sw(ohci, next, size, format, arg...)      \
    do {                                                   \
        if (next) {                                        \
            unsigned s_len;                                \
            s_len = snprintf(*next, *size, format, ##arg); \
            *size -= s_len;                                \
            *next += s_len;                                \
        } else                                             \
            ohci_dbg(ohci, format, ##arg);                 \
    } while (0);


static void ohci_dump_intr_mask(
    struct ohci_hcd *ohci,
    char            *label,
    unsigned int     mask,
    char           **next,
    unsigned        *size) {
    ohci_dbg_sw(ohci, next, size, "%s 0x%08x%s%s%s%s%s%s%s%s%s\n",
                label,
                mask,
                (mask & OHCI_INTR_MIE) ? " MIE" : "",
                (mask & OHCI_INTR_OC) ? " OC" : "",
                (mask & OHCI_INTR_RHSC) ? " RHSC" : "",
                (mask & OHCI_INTR_FNO) ? " FNO" : "",
                (mask & OHCI_INTR_UE) ? " UE" : "",
                (mask & OHCI_INTR_RD) ? " RD" : "",
                (mask & OHCI_INTR_SF) ? " SF" : "",
                (mask & OHCI_INTR_WDH) ? " WDH" : "",
                (mask & OHCI_INTR_SO) ? " SO" : "");
}

static void maybe_print_eds(
    struct ohci_hcd *ohci,
    char            *label,
    unsigned int     value,
    char           **next,
    unsigned        *size) {
    if (value)
        ohci_dbg_sw(ohci, next, size, "%s %08x\n", label, value);
}

static char *hcfs2string(int state) {
    switch (state) {
    case OHCI_USB_RESET:
        return "reset";
    case OHCI_USB_RESUME:
        return "resume";
    case OHCI_USB_OPER:
        return "operational";
    case OHCI_USB_SUSPEND:
        return "suspend";
    }
    return "?";
}

// dump control and status registers
static void
ohci_dump_status(struct ohci_hcd *controller, char **next, unsigned *size) {
    struct ohci_regs *regs = controller->regs;
    unsigned int      temp;

    temp = readl(&regs->revision) & 0xff;
    ohci_dbg_sw(controller, next, size,
                "OHCI %d.%d, %s legacy support registers\n",
                0x03 & (temp >> 4), (temp & 0x0f),
                (temp & 0x10) ? "with" : "NO");

    temp = readl(&regs->control);
    ohci_dbg_sw(controller, next, size,
                "control 0x%03x%s%s%s HCFS=%s%s%s%s%s CBSR=%d\n",
                temp,
                (temp & OHCI_CTRL_RWE) ? " RWE" : "",
                (temp & OHCI_CTRL_RWC) ? " RWC" : "",
                (temp & OHCI_CTRL_IR) ? " IR" : "",
                hcfs2string(temp & OHCI_CTRL_HCFS),
                (temp & OHCI_CTRL_BLE) ? " BLE" : "",
                (temp & OHCI_CTRL_CLE) ? " CLE" : "",
                (temp & OHCI_CTRL_IE) ? " IE" : "",
                (temp & OHCI_CTRL_PLE) ? " PLE" : "",
                temp & OHCI_CTRL_CBSR);

    temp = readl(&regs->cmdstatus);
    ohci_dbg_sw(controller, next, size,
                "cmdstatus 0x%05x SOC=%d%s%s%s%s\n", temp,
                (temp & OHCI_SOC) >> 16,
                (temp & OHCI_OCR) ? " OCR" : "",
                (temp & OHCI_BLF) ? " BLF" : "",
                (temp & OHCI_CLF) ? " CLF" : "",
                (temp & OHCI_HCR) ? " HCR" : "");

    ohci_dump_intr_mask(controller, "intrstatus",
                        readl(&regs->intrstatus), next, size);
    ohci_dump_intr_mask(controller, "intrenable",
                        readl(&regs->intrenable), next, size);
    // intrdisable always same as intrenable

    maybe_print_eds(controller, "ed_periodcurrent",
                    readl(&regs->ed_periodcurrent), next, size);

    maybe_print_eds(controller, "ed_controlhead",
                    readl(&regs->ed_controlhead), next, size);
    maybe_print_eds(controller, "ed_controlcurrent",
                    readl(&regs->ed_controlcurrent), next, size);

    maybe_print_eds(controller, "ed_bulkhead",
                    readl(&regs->ed_bulkhead), next, size);
    maybe_print_eds(controller, "ed_bulkcurrent",
                    readl(&regs->ed_bulkcurrent), next, size);

    maybe_print_eds(controller, "donehead",
                    readl(&regs->donehead), next, size);
}

#define dbg_port_sw(hc, num, value, next, size)     \
    ohci_dbg_sw(hc, next, size,                     \
                "roothub.portstatus [%d] "          \
                "0x%08x%s%s%s%s%s%s%s%s%s%s%s%s\n", \
                num, temp,                          \
                (temp & RH_PS_PRSC) ? " PRSC" : "", \
                (temp & RH_PS_OCIC) ? " OCIC" : "", \
                (temp & RH_PS_PSSC) ? " PSSC" : "", \
                (temp & RH_PS_PESC) ? " PESC" : "", \
                (temp & RH_PS_CSC) ? " CSC" : "",   \
                                                    \
                (temp & RH_PS_LSDA) ? " LSDA" : "", \
                (temp & RH_PS_PPS) ? " PPS" : "",   \
                (temp & RH_PS_PRS) ? " PRS" : "",   \
                (temp & RH_PS_POCI) ? " POCI" : "", \
                (temp & RH_PS_PSS) ? " PSS" : "",   \
                                                    \
                (temp & RH_PS_PES) ? " PES" : "",   \
                (temp & RH_PS_CCS) ? " CCS" : "");


static void
ohci_dump_roothub(
    struct ohci_hcd *controller,
    int              verbose,
    char           **next,
    unsigned        *size) {
    unsigned int temp, ndp, i;

    temp = roothub_a(controller);
    if (temp == ~(unsigned int)0)
        return;
    ndp = (temp & RH_A_NDP);

    if (verbose) {
        ohci_dbg_sw(controller, next, size,
                    "roothub.a %08x POTPGT=%d%s%s%s%s%s NDP=%d\n", temp,
                    ((temp & RH_A_POTPGT) >> 24) & 0xff,
                    (temp & RH_A_NOCP) ? " NOCP" : "",
                    (temp & RH_A_OCPM) ? " OCPM" : "",
                    (temp & RH_A_DT) ? " DT" : "",
                    (temp & RH_A_NPS) ? " NPS" : "",
                    (temp & RH_A_PSM) ? " PSM" : "",
                    ndp);
        temp = roothub_b(controller);
        ohci_dbg_sw(controller, next, size,
                    "roothub.b %08x PPCM=%04x DR=%04x\n",
                    temp,
                    (temp & RH_B_PPCM) >> 16,
                    (temp & RH_B_DR));
        temp = roothub_status(controller);
        ohci_dbg_sw(controller, next, size,
                    "roothub.status %08x%s%s%s%s%s%s\n",
                    temp,
                    (temp & RH_HS_CRWE) ? " CRWE" : "",
                    (temp & RH_HS_OCIC) ? " OCIC" : "",
                    (temp & RH_HS_LPSC) ? " LPSC" : "",
                    (temp & RH_HS_DRWE) ? " DRWE" : "",
                    (temp & RH_HS_OCI) ? " OCI" : "",
                    (temp & RH_HS_LPS) ? " LPS" : "");
    }

    for (i = 0; i < ndp; i++) {
        temp = roothub_portstatus(controller, i);
        dbg_port_sw(controller, i, temp, next, size);
    }
}

static void ohci_dump(struct ohci_hcd *controller, int verbose) {
    ohci_dbg(controller, "OHCI controller state\n");

    // dumps some of the state we know about
    ohci_dump_status(controller, NULL, 0);
    if (controller->hcca)
        ohci_dbg(controller,
                 "hcca frame #%04x\n", controller->hcca->frame_no);
    ohci_dump_roothub(controller, 1, NULL, 0);
}

static const char data0[] = "DATA0";
static const char data1[] = "DATA1";

static void       ohci_dump_td(struct ohci_hcd *ohci, char *label, struct td *td) {
    unsigned int tmp = le32_to_cpup(&td->hwINFO);

    ohci_dbg(ohci, "%s td %p%s; urb %p index %d; hw next td %08x",
                   label, td,
             (tmp & TD_DONE) ? " (DONE)" : "",
                   td->urb, td->index,
                   le32_to_cpup(&td->hwNextTD));
    const char  *toggle, *pid;
    unsigned int cbp, be;

    switch (tmp & TD_T) {
    case TD_T_DATA0:
        toggle = data0;
        break;
    case TD_T_DATA1:
        toggle = data1;
        break;
    case TD_T_TOGGLE:
        toggle = "(CARRY)";
        break;
    default:
        toggle = "(?)";
        break;
    }
    switch (tmp & TD_DP) {
    case TD_DP_SETUP:
        pid = "SETUP";
        break;
    case TD_DP_IN:
        pid = "IN";
        break;
    case TD_DP_OUT:
        pid = "OUT";
        break;
    default:
        pid = "(bad pid)";
        break;
    }
    ohci_dbg(ohci, "     info %08x CC=%x %s DI=%d %s %s", tmp,
                   TD_CC_GET(tmp), /* EC, */ toggle,
                   (tmp & TD_DI) >> 21, pid,
             (tmp & TD_R) ? "R" : "");
    cbp = le32_to_cpup(&td->hwCBP);
    be  = le32_to_cpup(&td->hwBE);
    ohci_dbg(ohci, "     cbp %08x be %08x (len %d)", cbp, be,
             cbp ? (be + 1 - cbp) : 0);
}

/* caller MUST own hcd spinlock if verbose is set! */
static void __attribute__((unused))
ohci_dump_ed(struct ohci_hcd *ohci, char *label, struct ed *ed, int verbose) {
    unsigned int tmp  = ed->hwINFO;
    char        *type = "";

    ohci_dbg(ohci, "%s, ed %p state 0x%x type %s; next ed %08x",
             label,
             ed, ed->state, edstring(ed->type),
             le32_to_cpup(&ed->hwNextED));
    switch (tmp & (ED_IN | ED_OUT)) {
    case ED_OUT:
        type = "-OUT";
        break;
    case ED_IN:
        type = "-IN";
        break;
        /* else from TDs ... control */
    }
    ohci_dbg(ohci,
             "  info %08x MAX=%d%s%s%s EP=%d%s DEV=%d", le32_to_cpu(tmp),
             0x03ff & (le32_to_cpu(tmp) >> 16),
             (tmp & ED_DEQUEUE) ? " DQ" : "",
             (tmp & ED_SKIP) ? " SKIP" : "",
             (tmp & ED_LOWSPEED) ? " LOW" : "",
             0x000f & (le32_to_cpu(tmp) >> 7),
             type,
             0x007f & le32_to_cpu(tmp));
    ohci_dbg(ohci, "  tds: head %08x %s%s tail %08x%s",
             tmp = le32_to_cpup(&ed->hwHeadP),
             (ed->hwHeadP & ED_C) ? data1 : data0,
             (ed->hwHeadP & ED_H) ? " HALT" : "",
             le32_to_cpup(&ed->hwTailP),
             verbose ? "" : " (not listing)");
    if (verbose) {
        struct list_head *tmp;

        /* use ed->td_list because HC concurrently modifies
         * hwNextTD as it accumulates ed_donelist.
         */
        list_for_each(tmp, &ed->td_list) {
            struct td *td;
            td = list_entry(tmp, struct td, td_list);
            ohci_dump_td(ohci, "  ->", td);
        }
    }
}

#else
static inline void ohci_dump(struct ohci_hcd *controller, int verbose) {}

#endif /* DEBUG */
