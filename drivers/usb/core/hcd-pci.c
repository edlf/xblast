/*
 * (C) Copyright David Brownell 2000-2002
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the
 * Free Software Foundation; either version 2 of the License, or (at your
 * option) any later version.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY
 * or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU General Public License
 * for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software Foundation,
 * Inc., 675 Mass Ave, Cambridge, MA 02139, USA.
 */

#include "../usb_wrapper.h"
#include "hcd.h"


/* PCI-based HCs are normal, but custom bus glue should be ok */


/* configure so an HC device and id are always provided */
/* always called with process context; sleeping is OK */

/**
 * usb_hcd_pci_probe - initialize PCI-based HCDs
 * @dev: USB Host Controller being probed
 * @id: pci hotplug id connecting controller to HCD framework
 * Context: !in_interrupt()
 *
 * Allocates basic PCI resources for this USB host controller, and
 * then invokes the start() method for the HCD associated with it
 * through the hotplug entry's driver_data.
 *
 * Store this function in the HCD's struct pci_driver as probe().
 */
int usb_hcd_pci_probe(struct pci_dev *dev, const struct pci_device_id *id) {
    struct hc_driver *driver;
    unsigned long     resource;
    void             *base;
    struct usb_hcd   *hcd;
    int               retval;
    char              buf[8];
#ifdef DEBUG_MODE
    char *bufp = buf;
#endif

    if (!id || !(driver = (struct hc_driver *)id->driver_data)) {
        return -EINVAL;
    }

    if (pci_enable_device(dev) < 0) {
        return -ENODEV;
    }

    if (!dev->irq) {
        err("Found HC with no IRQ.  Check BIOS/PCI %s setup!",
            dev->slot_name);
        return -ENODEV;
    }

    resource = pci_resource_start(dev, 0);
    base     = ioremap_nocache(resource, 0);
    if (base == NULL) {
        dbg("error mapping memory");
        retval = -EFAULT;
    clean_1:
        err("init %s fail, %d", dev->slot_name, retval);
        return retval;
    }

    pci_set_master(dev);

    hcd = driver->hcd_alloc();
    if (hcd == NULL) {
        dbg("hcd alloc fail");
        retval = -ENOMEM;
        goto clean_1;
    }
    pci_set_drvdata(dev, hcd);
    hcd->driver          = driver;
    hcd->description     = driver->description;
    hcd->pdev            = dev;
    hcd->self.bus_name   = dev->slot_name;
    hcd->product_desc    = dev->dev.name;
    hcd->self.controller = &dev->dev;
    hcd->controller      = hcd->self.controller;

    if ((retval = hcd_buffer_create(hcd)) != 0) {
    clean_3:
        driver->hcd_free(hcd);
        goto clean_1;
    }

    dev_info(hcd->controller, "%s\n", hcd->product_desc);

    sprintf(buf, "%d", dev->irq);
    if (request_irq(dev->irq, usb_hcd_irq, SA_SHIRQ, hcd->description, hcd) != 0) {
        dev_err(hcd->controller,
                "request interrupt %s failed\n", bufp);
        retval = -EBUSY;
        goto clean_3;
    }
    hcd->irq  = dev->irq;

    hcd->regs = base;
    dev_info(hcd->controller, "irq %s, pci mem %p\n", bufp, base);

    usb_bus_init(&hcd->self);
    hcd->self.op     = &usb_hcd_operations;
    hcd->self.hcpriv = (void *)hcd;

    INIT_LIST_HEAD(&hcd->dev_list);

    usb_register_bus(&hcd->self);

    if ((retval = driver->start(hcd)) < 0)
        usb_hcd_pci_remove(dev);

    return retval;
}


/* may be called without controller electrically present */
/* may be called with controller, bus, and devices active */

/**
 * usb_hcd_pci_remove - shutdown processing for PCI-based HCDs
 * @dev: USB Host Controller being removed
 * Context: !in_interrupt()
 *
 * Reverses the effect of usb_hcd_pci_probe(), first invoking
 * the HCD's stop() method.  It is always called from a thread
 * context, normally "rmmod", "apmd", or something similar.
 *
 * Store this function in the HCD's struct pci_driver as remove().
 */
void usb_hcd_pci_remove(struct pci_dev *dev) {
    struct usb_hcd    *hcd;
    struct usb_device *hub;

    hcd = pci_get_drvdata(dev);
    if (!hcd)
        return;
    dev_info(hcd->controller, "remove, state %x\n", hcd->state);

    if (in_interrupt())
        BUG();

    hub        = hcd->self.root_hub;
    hcd->state = USB_STATE_QUIESCING;

    dev_dbg(hcd->controller, "roothub graceful disconnect\n");
    usb_disconnect(&hub);

    hcd->driver->stop(hcd);
    hcd_buffer_destroy(hcd);
    hcd->state = USB_STATE_HALT;
    pci_set_drvdata(dev, 0);

    free_irq(hcd->irq, hcd);

    usb_deregister_bus(&hcd->self);
    if (atomic_read(&hcd->self.refcnt) != 1) {
        dev_warn(hcd->controller,
                 "dangling refs (%d) to bus %d!\n",
                 atomic_read(&hcd->self.refcnt) - 1,
                 hcd->self.busnum);
    }
    hcd->driver->hcd_free(hcd);
}
