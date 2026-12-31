// SPDX-License-Identifier: GPL-1.0-or-later

/*
 * OHCI HCD (Host Controller Driver) for USB.
 *
 * (C) Copyright 1999 Roman Weissgaerber <weissg@vienna.at>
 * (C) Copyright 2000-2002 David Brownell <dbrownell@users.sourceforge.net>
 */

#include "ohci.h"
#include "string.h"

/*
 * OHCI Root Hub ... the nonsharable stuff
 */

static uint32_t check_answer(uint32_t value) {
    if (value == NO_ANSWER) {
        ohci_disable();
    }
    return value;
}

uint32_t roothub_a(void) {
    return check_answer(readl(&OHCI_REGS->roothub.a));
}

uint32_t roothub_b(void) {
    return readl(&OHCI_REGS->roothub.b);
}

uint32_t roothub_status(void) {
    return readl(&OHCI_REGS->roothub.status);
}

uint32_t roothub_portstatus(int port) {
    return check_answer(readl(&OHCI_REGS->roothub.portstatus[port]));
}

/* What the interrupt endpoint of a hub sends: a bit for the hub, then one for
 * each port that changed. Returns the length, 0 if nothing did.
 */
int ohci_hub_status_data(uint8_t* buf) {
    const int ports   = roothub_a() & RH_A_NDP;
    const int length  = ports > 7 ? 2 : 1;
    uint16_t  changed = 0;

    if (ports > MAX_ROOT_PORTS) {
        /* retry later; "should not happen" */
        usbprintk("bogus NDP=%d\n", ports);
        return 0;
    }

    if (roothub_status() & RH_HS_CHANGES) {
        changed |= 1;
    }
    for (int i = 0; i < ports; i++) {
        if (roothub_portstatus(i) & RH_PS_CHANGES) {
            changed |= 1 << (i + 1);
        }
    }

    memcpy(buf, &changed, length);
    return changed != 0 ? length : 0;
}

static void get_hub_descriptor(struct usb_hub_descriptor* desc) {
    const uint32_t a               = roothub_a();
    const uint32_t b               = roothub_b();
    const int      ports           = a & RH_A_NDP;
    uint16_t       characteristics = 0;

    if (a & RH_A_PSM) {
        characteristics |= HUB_CHAR_PORT_POWER;
    }
    if (a & RH_A_NOCP) {
        characteristics |= HUB_CHAR_NO_OVERCURRENT;
    } else if (a & RH_A_OCPM) {
        characteristics |= HUB_CHAR_PORT_OVERCURRENT;
    }

    desc->bDescLength         = 7 + 2 * (1 + ports / 8);
    desc->bDescriptorType     = USB_DT_HUB;
    desc->bNbrPorts           = ports;
    desc->wHubCharacteristics = characteristics;
    desc->bPwrOn2PwrGood      = (a & RH_A_POTPGT) >> 24;
    desc->bHubContrCurrent    = 0;

    /* two bitmaps next to each other:  ports removable, and usb 1.0 legacy PortPwrCtrlMask */
    desc->DeviceRemovable[0]  = b & RH_B_DR;
    if (ports > 7) {
        desc->DeviceRemovable[1] = (b & RH_B_DR) >> 8;
        desc->DeviceRemovable[2] = 0xff;
    } else {
        desc->DeviceRemovable[1] = 0xff;
    }
}

static int clear_hub_feature(uint16_t feature) {
    switch (feature) {
    case C_HUB_OVER_CURRENT:
        writel(RH_HS_OCIC, &OHCI_REGS->roothub.status);
        return 0;
    case C_HUB_LOCAL_POWER:
        return 0;
    default:
        return -EPIPE;
    }
}

/* Writing a bit of the status clears what it stands for */
static int clear_port_feature(int port, uint16_t feature) {
    uint32_t bit;

    switch (feature) {
    case USB_PORT_FEAT_ENABLE:
        bit = RH_PS_CCS;
        break;
    case USB_PORT_FEAT_C_ENABLE:
        bit = RH_PS_PESC;
        break;
    case USB_PORT_FEAT_C_SUSPEND:
        bit = RH_PS_PSSC;
        break;
    case USB_PORT_FEAT_C_CONNECTION:
        bit = RH_PS_CSC;
        break;
    case USB_PORT_FEAT_C_OVER_CURRENT:
        bit = RH_PS_OCIC;
        break;
    case USB_PORT_FEAT_C_RESET:
        bit = RH_PS_PRSC;
        break;
    default:
        return -EPIPE;
    }
    writel(bit, &OHCI_REGS->roothub.portstatus[port]);
    return 0;
}

static int set_port_feature(int port, uint16_t feature) {
    uint32_t* const status = &OHCI_REGS->roothub.portstatus[port];

    switch (feature) {
    case USB_PORT_FEAT_POWER:
        writel(RH_PS_PPS, status);
        return 0;
    case USB_PORT_FEAT_RESET:
        if (readl(status) & RH_PS_CCS) {
            writel(RH_PS_PRS, status);
        }
        return 0;
    default:
        return -EPIPE;
    }
}

static int port_control(uint16_t request, uint16_t feature, int port, uint8_t* buf) {
    uint32_t status;

    if (port < 0 || port >= usb_hcd.root_hub->maxchild) {
        return -EPIPE;
    }

    switch (request) {
    case ClearPortFeature:
        return clear_port_feature(port, feature);
    case SetPortFeature:
        return set_port_feature(port, feature);
    default:                               /* GetPortStatus */
        status = roothub_portstatus(port); /* Same layout as for the hub */
        memcpy(buf, &status, sizeof(status));
        if (status >> 16) { /* Something changed */
            ohci_dump_port("GetStatus", port + 1, status);
        }
        return 0;
    }
}

/* Answers a request for the root hub. Returns 0, or -EPIPE like a stall if it isn't supported. */
int ohci_hub_control(uint16_t request, uint16_t value, uint16_t index, uint8_t* buf) {
    uint32_t status;

    switch (request) {
    case ClearHubFeature:
        return clear_hub_feature(value);
    case GetHubDescriptor:
        get_hub_descriptor((struct usb_hub_descriptor*)buf);
        return 0;
    case GetHubStatus:
        /* The register has the status in the lower half and the changes in the upper one, like the answer */
        status = roothub_status() & ~(RH_HS_CRWE | RH_HS_DRWE);
        memcpy(buf, &status, sizeof(status));
        return 0;
    case ClearPortFeature:
    case SetPortFeature:
    case GetPortStatus:
        return port_control(request, value, index - 1, buf);
    default:
        return -EPIPE;
    }
}
