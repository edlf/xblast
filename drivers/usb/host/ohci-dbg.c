/*
 * OHCI HCD (Host Controller Driver) for USB.
 *
 * (C) Copyright 1999 Roman Weissgaerber <weissg@vienna.at>
 * (C) Copyright 2000-2002 David Brownell <dbrownell@users.sourceforge.net>
 *
 * This file is licenced under the GPL.
 */


#ifdef DEBUG

static void ohci_dump_intr_mask(
    struct ohci_hcd *ohci,
    char            *label,
    unsigned int     mask) {
    ohci_dbg(ohci, "%s 0x%08x%s%s%s%s%s%s%s%s%s\n",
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
    unsigned int     value) {
    if (value)
        ohci_dbg(ohci, "%s %08x\n", label, value);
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
ohci_dump_status(struct ohci_hcd *controller) {
    struct ohci_regs *regs = controller->regs;
    unsigned int      temp;

    temp = readl(&regs->revision) & 0xff;
    ohci_dbg(controller,
             "OHCI %d.%d, %s legacy support registers\n",
             0x03 & (temp >> 4), (temp & 0x0f),
             (temp & 0x10) ? "with" : "NO");

    temp = readl(&regs->control);
    ohci_dbg(controller,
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
    ohci_dbg(controller,
             "cmdstatus 0x%05x SOC=%d%s%s%s%s\n", temp,
             (temp & OHCI_SOC) >> 16,
             (temp & OHCI_OCR) ? " OCR" : "",
             (temp & OHCI_BLF) ? " BLF" : "",
             (temp & OHCI_CLF) ? " CLF" : "",
             (temp & OHCI_HCR) ? " HCR" : "");

    ohci_dump_intr_mask(controller, "intrstatus",
                        readl(&regs->intrstatus));
    ohci_dump_intr_mask(controller, "intrenable",
                        readl(&regs->intrenable));
    // intrdisable always same as intrenable

    maybe_print_eds(controller, "ed_periodcurrent",
                    readl(&regs->ed_periodcurrent));

    maybe_print_eds(controller, "ed_controlhead",
                    readl(&regs->ed_controlhead));
    maybe_print_eds(controller, "ed_controlcurrent",
                    readl(&regs->ed_controlcurrent));

    maybe_print_eds(controller, "ed_bulkhead",
                    readl(&regs->ed_bulkhead));
    maybe_print_eds(controller, "ed_bulkcurrent",
                    readl(&regs->ed_bulkcurrent));

    maybe_print_eds(controller, "donehead",
                    readl(&regs->donehead));
}

#define dbg_port_sw(hc, num, value)              \
    ohci_dbg(hc,                                 \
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
    int              verbose) {
    unsigned int temp, ndp, i;

    temp = roothub_a(controller);
    if (temp == ~(unsigned int)0)
        return;
    ndp = (temp & RH_A_NDP);

    if (verbose) {
        ohci_dbg(controller,
                 "roothub.a %08x POTPGT=%d%s%s%s%s%s NDP=%d\n", temp,
                 ((temp & RH_A_POTPGT) >> 24) & 0xff,
                 (temp & RH_A_NOCP) ? " NOCP" : "",
                 (temp & RH_A_OCPM) ? " OCPM" : "",
                 (temp & RH_A_DT) ? " DT" : "",
                 (temp & RH_A_NPS) ? " NPS" : "",
                 (temp & RH_A_PSM) ? " PSM" : "",
                 ndp);
        temp = roothub_b(controller);
        ohci_dbg(controller,
                 "roothub.b %08x PPCM=%04x DR=%04x\n",
                 temp,
                 (temp & RH_B_PPCM) >> 16,
                 (temp & RH_B_DR));
        temp = roothub_status(controller);
        ohci_dbg(controller,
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
        dbg_port_sw(controller, i, temp);
    }
}

static void ohci_dump(struct ohci_hcd *controller, int verbose) {
    ohci_dbg(controller, "OHCI controller state\n");

    // dumps some of the state we know about
    ohci_dump_status(controller);
    if (controller->hcca)
        ohci_dbg(controller,
                 "hcca frame #%04x\n", controller->hcca->frame_no);
    ohci_dump_roothub(controller, verbose);
}

#else
static inline void ohci_dump(struct ohci_hcd *controller, int verbose) {}

#endif /* DEBUG */
