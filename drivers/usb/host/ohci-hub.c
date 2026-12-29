// SPDX-License-Identifier: GPL-1.0-or-later

/*
 * OHCI HCD (Host Controller Driver) for USB.
 *
 * (C) Copyright 1999 Roman Weissgaerber <weissg@vienna.at>
 * (C) Copyright 2000-2002 David Brownell <dbrownell@users.sourceforge.net>
 */


/*
 * OHCI Root Hub ... the nonsharable stuff
 */

#define read_roothub(register) ({ \
    uint32_t temp = readl (&OHCI_REGS->roothub.register); \
    if (temp == -1) { \
        ohci_disable (); \
    } \
    temp; })

static uint32_t        roothub_a(void) { return read_roothub(a); }
static inline uint32_t roothub_b(void) { return readl(&OHCI_REGS->roothub.b); }
static inline uint32_t roothub_status(void) { return readl(&OHCI_REGS->roothub.status); }
static uint32_t        roothub_portstatus(int i) { return read_roothub(portstatus[i]); }


#define dbg_port(label, num, value)           \
    usbprintk(                                \
        "%s roothub.portstatus [%d] "         \
        "= 0x%08x%s%s%s%s%s%s%s%s%s%s%s%s\n", \
        label, num, value,                    \
        (value & RH_PS_PRSC) ? " PRSC" : "",  \
        (value & RH_PS_OCIC) ? " OCIC" : "",  \
        (value & RH_PS_PSSC) ? " PSSC" : "",  \
        (value & RH_PS_PESC) ? " PESC" : "",  \
        (value & RH_PS_CSC) ? " CSC" : "",    \
                                              \
        (value & RH_PS_LSDA) ? " LSDA" : "",  \
        (value & RH_PS_PPS) ? " PPS" : "",    \
        (value & RH_PS_PRS) ? " PRS" : "",    \
        (value & RH_PS_POCI) ? " POCI" : "",  \
        (value & RH_PS_PSS) ? " PSS" : "",    \
                                              \
        (value & RH_PS_PES) ? " PES" : "",    \
        (value & RH_PS_CCS) ? " CCS" : "");


/* What the interrupt endpoint of a hub sends: a bit for the hub, then one for
 * each port that changed. Returns the length, 0 if nothing did.
 */
int ohci_hub_status_data(uint8_t* buf) {
    int ports, i, changed = 0, length = 1;

    ports = roothub_a() & RH_A_NDP;
    if (ports > MAX_ROOT_PORTS) {
        if (ohci.disabled) {
            return -ESHUTDOWN;
        }
        usbprintk("bogus NDP=%d, rereads as NDP=%d\n",
                  ports, readl(&OHCI_REGS->roothub.a) & RH_A_NDP);
        /* retry later; "should not happen" */
        return 0;
    }

    /* init status */
    if (roothub_status() & (RH_HS_LPSC | RH_HS_OCIC)) {
        buf[0] = changed = 1;
    } else {
        buf[0] = 0;
    }
    if (ports > 7) {
        buf[1] = 0;
        length++;
    }

    /* look at each port */
    for (i = 0; i < ports; i++) {
        uint32_t status = roothub_portstatus(i);

        status &= RH_PS_CSC | RH_PS_PESC | RH_PS_PSSC | RH_PS_OCIC | RH_PS_PRSC;
        if (status) {
            changed = 1;
            if (i < 7) {
                buf[0] |= 1 << (i + 1);
            } else {
                buf[1] |= 1 << (i - 7);
            }
        }
    }
    return changed ? length : 0;
}


static void
ohci_hub_descriptor(
    struct usb_hub_descriptor* desc) {
    uint32_t rh    = roothub_a();
    int      ports = rh & RH_A_NDP;
    uint16_t temp;

    desc->bDescriptorType  = 0x29;
    desc->bPwrOn2PwrGood   = (rh & RH_A_POTPGT) >> 24;
    desc->bHubContrCurrent = 0;

    desc->bNbrPorts        = ports;
    temp                   = 1 + (ports / 8);
    desc->bDescLength      = 7 + 2 * temp;

    temp                   = 0;
    if (rh & RH_A_PSM) { /* per-port power switching? */
        temp |= 0x0001;
    }
    if (rh & RH_A_NOCP) { /* no overcurrent reporting? */
        temp |= 0x0010;
    } else if (rh & RH_A_OCPM) { /* per-port overcurrent reporting? */
        temp |= 0x0008;
    }
    desc->wHubCharacteristics = temp;

    /* two bitmaps next to each other:  ports removable, and usb 1.0 legacy PortPwrCtrlMask */
    rh                        = roothub_b();
    desc->DeviceRemovable[0]  = rh & RH_B_DR;
    if (ports > 7) {
        desc->DeviceRemovable[1] = (rh & RH_B_DR) >> 8;
        desc->DeviceRemovable[2] = 0xff;
    } else {
        desc->DeviceRemovable[1] = 0xff;
    }
}


int ohci_hub_control(
    uint16_t typeReq,
    uint16_t wValue,
    uint16_t wIndex,
    uint8_t* buf) {
    int      ports = usb_hcd.root_hub->maxchild;
    uint32_t temp;
    int      retval = 0;

    switch (typeReq) {
    case ClearHubFeature:
        switch (wValue) {
        case C_HUB_OVER_CURRENT:
            writel(RH_HS_OCIC, &OHCI_REGS->roothub.status);
            break;
        case C_HUB_LOCAL_POWER:
            break;
        default:
            goto error;
        }
        break;
    case ClearPortFeature:
        if (!wIndex || wIndex > ports) {
            goto error;
        }
        wIndex--;

        switch (wValue) {
        case USB_PORT_FEAT_ENABLE:
            temp = RH_PS_CCS;
            break;
        case USB_PORT_FEAT_C_ENABLE:
            temp = RH_PS_PESC;
            break;
        case USB_PORT_FEAT_C_SUSPEND:
            temp = RH_PS_PSSC;
            break;
        case USB_PORT_FEAT_C_CONNECTION:
            temp = RH_PS_CSC;
            break;
        case USB_PORT_FEAT_C_OVER_CURRENT:
            temp = RH_PS_OCIC;
            break;
        case USB_PORT_FEAT_C_RESET:
            temp = RH_PS_PRSC;
            break;
        default:
            goto error;
        }
        writel(temp, &OHCI_REGS->roothub.portstatus[wIndex]);
        break;
    case GetHubDescriptor:
        ohci_hub_descriptor((struct usb_hub_descriptor*)buf);
        break;
    case GetHubStatus:
        /* The register has the status in the lower half and the changes in the upper one, like the answer */
        temp = roothub_status() & ~(RH_HS_CRWE | RH_HS_DRWE);
        memcpy(buf, &temp, sizeof(temp));
        break;
    case GetPortStatus:
        if (!wIndex || wIndex > ports) {
            goto error;
        }
        wIndex--;
        temp = roothub_portstatus(wIndex); /* Same layout as for the hub */
        memcpy(buf, &temp, sizeof(temp));

        if (temp >> 16) { /* Something changed */
            dbg_port("GetStatus", wIndex + 1, temp);
        }
        break;
    case SetPortFeature:
        if (!wIndex || wIndex > ports) {
            goto error;
        }
        wIndex--;
        switch (wValue) {
        case USB_PORT_FEAT_POWER:
            writel(RH_PS_PPS,
                   &OHCI_REGS->roothub.portstatus[wIndex]);
            break;
        case USB_PORT_FEAT_RESET:
            temp = readl(&OHCI_REGS->roothub.portstatus[wIndex]);
            if (temp & RH_PS_CCS) {
                writel(RH_PS_PRS,
                       &OHCI_REGS->roothub.portstatus[wIndex]);
            }
            break;
        default:
            goto error;
        }
        break;

    default:
    error:
        /* "protocol stall" on error */
        retval = -EPIPE;
    }
    return retval;
}
