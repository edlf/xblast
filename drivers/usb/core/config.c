// SPDX-License-Identifier: GPL-2.0-only

#include "hcd.h"
#include "string.h"
#include "usb.h"
#include <stdlib.h>

#define USB_MAXALTSETTING 128 /* Hard limit */
#define USB_MAXENDPOINTS  30  /* Hard limit */

/* these maximums are arbitrary */
#define USB_MAXCONFIG     8
#define USB_MAXINTERFACES 32

/*
 * A device sends its configuration as one block: the configuration descriptor,
 * then each interface followed by its endpoints. Descriptors of a class or
 * vendor can be anywhere after the first one. They all start with their length
 * and type.
 */
struct descriptors {
    const uint8_t* next;
    int            size; /* Bytes left */
};

/* Of the next descriptor, 0 if there are no more */
static uint8_t next_type(const struct descriptors* left) {
    if (left->size < (int)sizeof(struct usb_descriptor_header)) {
        return 0;
    }
    return ((const struct usb_descriptor_header*)left->next)->bDescriptorType;
}

/* The next descriptor has at least that many bytes, and isn't cut off */
static bool is_next_valid(const struct descriptors* left, int size) {
    if (left->size < size || left->next[0] < size || left->next[0] > left->size) {
        usbprintk("invalid descriptor, %d bytes left\n", left->size);
        return false;
    }
    return true;
}

static void go_to_next(struct descriptors* left) {
    const uint8_t length = left->next[0];

    left->next += length;
    left->size -= length;
}

/* Copies the start of the next descriptor and goes to the one after it */
static bool take_descriptor(struct descriptors* left, void* copy, int size) {
    if (!is_next_valid(left, size)) {
        return false;
    }

    memcpy(copy, left->next, size);
    go_to_next(left);
    return true;
}

/* Goes to the next descriptor that is not specific to a class or vendor, if there's any */
static bool skip_specific_descriptors(struct descriptors* left) {
    while (left->size >= (int)sizeof(struct usb_descriptor_header)) {
        if (!is_next_valid(left, sizeof(struct usb_descriptor_header))) {
            return false;
        }

        switch (next_type(left)) {
        case USB_DT_DEVICE:
        case USB_DT_CONFIG:
        case USB_DT_INTERFACE:
        case USB_DT_ENDPOINT:
            return true;
        }
        usbprintk("skipped descriptor 0x%X\n", next_type(left));
        go_to_next(left);
    }
    return true;
}

static bool usb_parse_setting(struct usb_host_interface* setting, struct descriptors* left) {
    int count = 0;

    if (!take_descriptor(left, &setting->desc, USB_DT_INTERFACE_SIZE) || !skip_specific_descriptors(left)) {
        return false;
    }
    if (setting->desc.bNumEndpoints > USB_MAXENDPOINTS) {
        usbprintk("too many endpoints\n");
        return false;
    }

    setting->endpoint = calloc(setting->desc.bNumEndpoints, sizeof(*setting->endpoint));
    if (!setting->endpoint) {
        usbprintk("out of memory\n");
        return false;
    }

    for (int i = 0; i < setting->desc.bNumEndpoints && next_type(left) == USB_DT_ENDPOINT; i++) {
        struct usb_endpoint_descriptor* endpoint = &setting->endpoint[count];

        if (!take_descriptor(left, endpoint, USB_DT_ENDPOINT_SIZE) || !skip_specific_descriptors(left)) {
            return false;
        }
        /* Number 0 is only for the control transfers. A driver that uses it would break them. */
        if ((endpoint->bEndpointAddress & USB_ENDPOINT_NUMBER_MASK) != 0) {
            count++;
        }
    }

    /* There can be fewer than announced. An empty entry would be taken for endpoint 0. */
    if (count != setting->desc.bNumEndpoints) {
        usbprintk("only %d endpoints out of %d\n", count, setting->desc.bNumEndpoints);
        setting->desc.bNumEndpoints = count;
    }
    return true;
}

/* Another setting of the interface before it, not a new interface */
static bool is_alternate_setting(const struct descriptors* left) {
    return left->size >= USB_DT_INTERFACE_SIZE && next_type(left) == USB_DT_INTERFACE &&
           ((const struct usb_interface_descriptor*)left->next)->bAlternateSetting != 0;
}

static bool usb_parse_interface(struct usb_interface* interface, struct descriptors* left) {
    /* Drivers look at the first setting even if the device didn't provide any */
    int max_settings = 1 + left->size / USB_DT_INTERFACE_SIZE;

    if (max_settings > USB_MAXALTSETTING) {
        max_settings = USB_MAXALTSETTING;
    }
    interface->altsetting = calloc(max_settings, sizeof(*interface->altsetting));
    if (!interface->altsetting) {
        usbprintk("out of memory\n");
        return false;
    }
    if (left->size == 0) {
        return true;
    }

    do {
        if (interface->num_altsetting == max_settings) {
            usbprintk("too many alternate settings\n");
            return false;
        }
        if (!usb_parse_setting(&interface->altsetting[interface->num_altsetting++], left)) {
            return false;
        }
    } while (is_alternate_setting(left));
    return true;
}

static bool usb_parse_configuration(struct usb_host_config* config, struct descriptors* left) {
    if (!take_descriptor(left, &config->desc, USB_DT_CONFIG_SIZE)) {
        return false;
    }
    if (config->desc.bNumInterfaces > USB_MAXINTERFACES) {
        usbprintk("too many interfaces\n");
        return false;
    }

    config->interface = calloc(config->desc.bNumInterfaces, sizeof(*config->interface));
    if (!config->interface) {
        usbprintk("out of memory\n");
        return false;
    }

    for (int i = 0; i < config->desc.bNumInterfaces; i++) {
        if (!skip_specific_descriptors(left) || !usb_parse_interface(&config->interface[i], left)) {
            return false;
        }
    }

    if (left->size > 0) {
        usbprintk("%d bytes of descriptors left\n", left->size);
    }
    return true;
}

static int usb_read_configuration(struct usb_device* dev, int index) {
    struct usb_config_descriptor start;
    struct descriptors           left;
    uint8_t*                     buffer;
    int                          length, result;

    /* The first 8 bytes tell how long everything is */
    result = usb_get_descriptor(dev, USB_DT_CONFIG, index, &start, 8);
    if (result < 8) {
        usbprintk("can't read the start of configuration %d (%d)\n", index, result);
        return result < 0 ? result : -EINVAL;
    }

    length = start.wTotalLength;
    buffer = malloc(length);
    if (!buffer) {
        usbprintk("out of memory\n");
        return -ENOMEM;
    }

    result = usb_get_descriptor(dev, USB_DT_CONFIG, index, buffer, length);
    if (result < length) {
        usbprintk("can't read configuration %d, %d bytes (%d)\n", index, length, result);
        result = result < 0 ? result : -EINVAL;
    } else {
        /* Not the length in the buffer. It could be another one than the first time. */
        left.next = buffer;
        left.size = length;
        result    = usb_parse_configuration(&dev->config[index], &left) ? 0 : -EINVAL;
    }
    free(buffer);
    return result;
}

/* If it fails, usb_free_configurations() still has to release what was read before */
int usb_read_configurations(struct usb_device* dev) {
    const int count  = dev->descriptor.bNumConfigurations;
    int       result = 0;

    if (count < 1 || count > USB_MAXCONFIG) {
        usbprintk("%d configurations\n", count);
        return -EINVAL;
    }

    dev->config = calloc(count, sizeof(*dev->config));
    if (!dev->config) {
        usbprintk("out of memory\n");
        return -ENOMEM;
    }

    for (int i = 0; i < count && result == 0; i++) {
        result = usb_read_configuration(dev, i);
    }
    return result;
}

static void free_interface(const struct usb_interface* interface) {
    for (int i = 0; i < interface->num_altsetting; i++) {
        free(interface->altsetting[i].endpoint);
    }
    free(interface->altsetting);
}

void usb_free_configurations(const struct usb_device* dev) {
    if (!dev->config) {
        return;
    }

    /* What wasn't read is 0 */
    for (int i = 0; i < dev->descriptor.bNumConfigurations; i++) {
        const struct usb_host_config* config = &dev->config[i];

        if (config->interface) {
            for (int j = 0; j < config->desc.bNumInterfaces; j++) {
                free_interface(&config->interface[j]);
            }
            free(config->interface);
        }
    }
    free(dev->config);
}
