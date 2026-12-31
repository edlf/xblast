// SPDX-License-Identifier: GPL-2.0-only

/* Prints the descriptors of a device */

#include "usb.h"

#ifdef SPITRACE

static void usb_show_device_descriptor(const struct usb_device_descriptor* desc) {
    usbprintk("  Length              = %2d%s\n", desc->bLength,
              desc->bLength == USB_DT_DEVICE_SIZE ? "" : " (!!!)");
    usbprintk("  DescriptorType      = %02x\n", desc->bDescriptorType);

    usbprintk("  USB version         = %x.%02x\n",
              desc->bcdUSB >> 8, desc->bcdUSB & 0xff);
    usbprintk("  Vendor:Product      = %04x:%04x\n",
              desc->idVendor, desc->idProduct);
    usbprintk("  MaxPacketSize0      = %d\n", desc->bMaxPacketSize0);
    usbprintk("  NumConfigurations   = %d\n", desc->bNumConfigurations);
    usbprintk("  Device version      = %x.%02x\n",
              desc->bcdDevice >> 8, desc->bcdDevice & 0xff);

    usbprintk("  Device Class:SubClass:Protocol = %02x:%02x:%02x\n",
              desc->bDeviceClass, desc->bDeviceSubClass, desc->bDeviceProtocol);
    switch (desc->bDeviceClass) {
    case 0:
        usbprintk("    Per-interface classes\n");
        break;
    case USB_CLASS_AUDIO:
        usbprintk("    Audio device class\n");
        break;
    case USB_CLASS_COMM:
        usbprintk("    Communications class\n");
        break;
    case USB_CLASS_HID:
        usbprintk("    Human Interface Devices class\n");
        break;
    case USB_CLASS_PRINTER:
        usbprintk("    Printer device class\n");
        break;
    case USB_CLASS_MASS_STORAGE:
        usbprintk("    Mass Storage device class\n");
        break;
    case USB_CLASS_HUB:
        usbprintk("    Hub device class\n");
        break;
    case USB_CLASS_VENDOR_SPEC:
        usbprintk("    Vendor class\n");
        break;
    default:
        usbprintk("    Unknown class\n");
    }
}

static void usb_show_config_descriptor(const struct usb_config_descriptor* desc) {
    usbprintk("Configuration:");
    usbprintk("  bLength             = %4d%s\n", desc->bLength,
              desc->bLength == USB_DT_CONFIG_SIZE ? "" : " (!!!)");
    usbprintk("  bDescriptorType     =   %02x\n", desc->bDescriptorType);
    usbprintk("  wTotalLength        = %04x\n", desc->wTotalLength);
    usbprintk("  bNumInterfaces      =   %02x\n", desc->bNumInterfaces);
    usbprintk("  bConfigurationValue =   %02x\n", desc->bConfigurationValue);
    usbprintk("  iConfiguration      =   %02x\n", desc->iConfiguration);
    usbprintk("  bmAttributes        =   %02x\n", desc->bmAttributes);
    usbprintk("  bMaxPower            = %4dmA\n", desc->bMaxPower * 2);
}

static void usb_show_interface_descriptor(const struct usb_interface_descriptor* desc) {
    usbprintk("  Alternate Setting: %2d\n", desc->bAlternateSetting);
    usbprintk("    bLength             = %4d%s\n", desc->bLength,
              desc->bLength == USB_DT_INTERFACE_SIZE ? "" : " (!!!)");
    usbprintk("    bDescriptorType     =   %02x\n", desc->bDescriptorType);
    usbprintk("    bInterfaceNumber    =   %02x\n", desc->bInterfaceNumber);
    usbprintk("    bAlternateSetting   =   %02x\n", desc->bAlternateSetting);
    usbprintk("    bNumEndpoints       =   %02x\n", desc->bNumEndpoints);
    usbprintk("    bInterface Class:SubClass:Protocol =   %02x:%02x:%02x\n",
              desc->bInterfaceClass, desc->bInterfaceSubClass, desc->bInterfaceProtocol);
    usbprintk("    iInterface          =   %02x\n", desc->iInterface);
}

static void usb_show_endpoint_descriptor(const struct usb_endpoint_descriptor* desc) {
    static const char* const types[4] = {"Control", "Isochronous", "Bulk", "Interrupt"};

    usbprintk("    Endpoint:\n");
    usbprintk("      bLength             = %4d%s\n",
              desc->bLength, desc->bLength == USB_DT_ENDPOINT_SIZE ? "" : " (!!!)");
    usbprintk("      bDescriptorType     =   %02x\n", desc->bDescriptorType);
    usbprintk("      bEndpointAddress    =   %02x (%s)\n", desc->bEndpointAddress,
              (desc->bmAttributes & USB_ENDPOINT_XFERTYPE_MASK) ==
                      USB_ENDPOINT_XFER_CONTROL
                  ? "i/o"
              : (desc->bEndpointAddress & USB_ENDPOINT_DIR_MASK) ? "in"
                                                                 : "out");
    usbprintk("      bmAttributes        =   %02x (%s)\n", desc->bmAttributes,
              types[USB_ENDPOINT_XFERTYPE_MASK & desc->bmAttributes]);
    usbprintk("      wMaxPacketSize      = %04x\n", desc->wMaxPacketSize);
    usbprintk("      bInterval           =   %02x\n", desc->bInterval);
}

static void usb_show_interface(const struct usb_host_interface* altsetting) {
    usb_show_interface_descriptor(&altsetting->desc);
    for (int i = 0; i < altsetting->desc.bNumEndpoints; i++) {
        usb_show_endpoint_descriptor(&altsetting->endpoint[i]);
    }
}

static void usb_show_config(const struct usb_host_config* config) {
    usb_show_config_descriptor(&config->desc);
    for (int i = 0; i < config->desc.bNumInterfaces; i++) {
        usbprintk("\n  Interface: %d\n", i);
        for (int j = 0; j < config->interface[i].num_altsetting; j++) {
            usb_show_interface(&config->interface[i].altsetting[j]);
        }
    }
}

void usb_show_device(const struct usb_device* dev) {
    usbprintk("%s (%s)\n", dev->name, dev->devpath);
    usb_show_device_descriptor(&dev->descriptor);
    for (int i = 0; i < dev->descriptor.bNumConfigurations; i++) {
        usb_show_config(&dev->config[i]);
    }
}

#endif /* SPITRACE */
