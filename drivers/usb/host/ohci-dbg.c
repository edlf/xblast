// SPDX-License-Identifier: GPL-1.0-or-later

/*
 * OHCI HCD (Host Controller Driver) for USB.
 *
 * (C) Copyright 1999 Roman Weissgaerber <weissg@vienna.at>
 * (C) Copyright 2000-2002 David Brownell <dbrownell@users.sourceforge.net>
 */

/* Prints the state of the controller */

#include "ohci.h"

#ifdef SPITRACE

static void ohci_dump_intr_mask(const char* label, uint32_t mask) {
    usbprintk("%s 0x%08x%s%s%s%s%s%s%s%s%s\n",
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

static void maybe_print_eds(const char* label, uint32_t value) {
    if (value) {
        usbprintk("%s %08x\n", label, value);
    }
}

const char* hcfs2string(uint32_t state) {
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
static void ohci_dump_status(void) {
    uint32_t temp;

    temp = readl(&OHCI_REGS->revision) & 0xff;
    usbprintk("OHCI %d.%d, %s legacy support registers\n",
              0x03 & (temp >> 4), (temp & 0x0f),
              (temp & 0x10) ? "with" : "NO");

    temp = readl(&OHCI_REGS->control);
    usbprintk("control 0x%03x%s%s%s HCFS=%s%s%s%s%s CBSR=%d\n",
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

    temp = readl(&OHCI_REGS->cmdstatus);
    usbprintk("cmdstatus 0x%05x SOC=%d%s%s%s%s\n", temp,
              (temp & OHCI_SOC) >> 16,
              (temp & OHCI_OCR) ? " OCR" : "",
              (temp & OHCI_BLF) ? " BLF" : "",
              (temp & OHCI_CLF) ? " CLF" : "",
              (temp & OHCI_HCR) ? " HCR" : "");

    ohci_dump_intr_mask("intrstatus",
                        readl(&OHCI_REGS->intrstatus));
    ohci_dump_intr_mask("intrenable",
                        readl(&OHCI_REGS->intrenable));
    // intrdisable always same as intrenable

    maybe_print_eds("ed_periodcurrent",
                    readl(&OHCI_REGS->ed_periodcurrent));

    maybe_print_eds("ed_controlhead",
                    readl(&OHCI_REGS->ed_controlhead));
    maybe_print_eds("ed_controlcurrent",
                    readl(&OHCI_REGS->ed_controlcurrent));

    maybe_print_eds("ed_bulkhead",
                    readl(&OHCI_REGS->ed_bulkhead));
    maybe_print_eds("ed_bulkcurrent",
                    readl(&OHCI_REGS->ed_bulkcurrent));

    maybe_print_eds("donehead",
                    readl(&OHCI_REGS->donehead));
}

void ohci_dump_port(const char* label, int port, uint32_t status) {
    usbprintk("%s roothub.portstatus [%d] = 0x%08x%s%s%s%s%s%s%s%s%s%s%s%s\n",
              label, port, status,
              (status & RH_PS_PRSC) ? " PRSC" : "",
              (status & RH_PS_OCIC) ? " OCIC" : "",
              (status & RH_PS_PSSC) ? " PSSC" : "",
              (status & RH_PS_PESC) ? " PESC" : "",
              (status & RH_PS_CSC) ? " CSC" : "",
              (status & RH_PS_LSDA) ? " LSDA" : "",
              (status & RH_PS_PPS) ? " PPS" : "",
              (status & RH_PS_PRS) ? " PRS" : "",
              (status & RH_PS_POCI) ? " POCI" : "",
              (status & RH_PS_PSS) ? " PSS" : "",
              (status & RH_PS_PES) ? " PES" : "",
              (status & RH_PS_CCS) ? " CCS" : "");
}

static void ohci_dump_roothub(void) {
    uint32_t temp = roothub_a();
    int      ndp;

    if (temp == NO_ANSWER) {
        return;
    }
    ndp = temp & RH_A_NDP;

    usbprintk("roothub.a %08x POTPGT=%d%s%s%s%s%s NDP=%d\n", temp,
              ((temp & RH_A_POTPGT) >> 24) & 0xff,
              (temp & RH_A_NOCP) ? " NOCP" : "",
              (temp & RH_A_OCPM) ? " OCPM" : "",
              (temp & RH_A_DT) ? " DT" : "",
              (temp & RH_A_NPS) ? " NPS" : "",
              (temp & RH_A_PSM) ? " PSM" : "",
              ndp);
    temp = roothub_b();
    usbprintk("roothub.b %08x PPCM=%04x DR=%04x\n",
              temp,
              (temp & RH_B_PPCM) >> 16,
              (temp & RH_B_DR));
    temp = roothub_status();
    usbprintk("roothub.status %08x%s%s%s%s%s%s\n",
              temp,
              (temp & RH_HS_CRWE) ? " CRWE" : "",
              (temp & RH_HS_OCIC) ? " OCIC" : "",
              (temp & RH_HS_LPSC) ? " LPSC" : "",
              (temp & RH_HS_DRWE) ? " DRWE" : "",
              (temp & RH_HS_OCI) ? " OCI" : "",
              (temp & RH_HS_LPS) ? " LPS" : "");

    for (int i = 0; i < ndp; i++) {
        ohci_dump_port("dump", i, roothub_portstatus(i));
    }
}

void ohci_dump(void) {
    usbprintk("OHCI controller state\n");

    // dumps some of the state we know about
    ohci_dump_status();
    if (ohci.hcca) {
        usbprintk("hcca frame #%04x\n", ohci.hcca->frame_no);
    }
    ohci_dump_roothub();
}

#endif /* SPITRACE */
