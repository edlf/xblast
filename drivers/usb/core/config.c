// SPDX-License-Identifier: GPL-2.0-only

#include "string.h"
#include "usb.h"
#include <stdlib.h>

#define USB_MAXALTSETTING 128 /* Hard limit */
#define USB_MAXENDPOINTS  30  /* Hard limit */

/* these maximums are arbitrary */
#define USB_MAXCONFIG       8
#define USB_ALTSETTINGALLOC 4
#define USB_MAXINTERFACES   32

static int usb_parse_endpoint(struct usb_host_endpoint* endpoint, uint8_t* buffer, int size) {
    struct usb_descriptor_header* header;
    int                           parsed = 0, numskipped;

    header                               = (struct usb_descriptor_header*)buffer;

    /* Everything should be fine being passed into here, but we sanity */
    /*  check JIC */
    if (size < USB_DT_ENDPOINT_SIZE || header->bLength > size) {
        usbprintk("ran out of descriptors parsing\n");
        return -1;
    }

    if (header->bLength < USB_DT_ENDPOINT_SIZE) {
        usbprintk("invalid endpoint descriptor length of %d\n", header->bLength);
        return -1;
    }

    if (header->bDescriptorType != USB_DT_ENDPOINT) {
        usbprintk("unexpected descriptor 0x%X, expecting endpoint, 0x%X\n",
                  header->bDescriptorType, USB_DT_ENDPOINT);
        return parsed;
    }

    if (header->bLength == USB_DT_ENDPOINT_AUDIO_SIZE) {
        memcpy(&endpoint->desc, buffer, USB_DT_ENDPOINT_AUDIO_SIZE);
    } else {
        memcpy(&endpoint->desc, buffer, USB_DT_ENDPOINT_SIZE);
    }


    buffer += header->bLength;
    size -= header->bLength;
    parsed += header->bLength;

    /* Skip over the rest of the Class Specific or Vendor Specific */
    /*  descriptors */
    numskipped = 0;
    while (size >= sizeof(struct usb_descriptor_header)) {
        header = (struct usb_descriptor_header*)buffer;

        if ((header->bLength > size) || (header->bLength < 2)) {
            usbprintk("invalid descriptor length of %d\n", header->bLength);
            return -1;
        }

        /* If we find another "proper" descriptor then we're done  */
        if ((header->bDescriptorType == USB_DT_ENDPOINT) ||
            (header->bDescriptorType == USB_DT_INTERFACE) ||
            (header->bDescriptorType == USB_DT_CONFIG) ||
            (header->bDescriptorType == USB_DT_DEVICE)) {
            break;
        }

        usbprintk("skipping descriptor 0x%X\n",
                  header->bDescriptorType);
        numskipped++;

        buffer += header->bLength;
        size -= header->bLength;
        parsed += header->bLength;
    }
    if (numskipped) {
        usbprintk("skipped %d class/vendor specific endpoint descriptors\n", numskipped);
    }

    return parsed;
}

static int usb_parse_interface(struct usb_interface* interface, uint8_t* buffer, int size) {
    int                           i, numskipped, retval, parsed = 0;
    int                           max_altsetting = USB_ALTSETTINGALLOC; /* There is room for */
    struct usb_descriptor_header* header;
    struct usb_host_interface*    ifp;

    interface->num_altsetting = 0;

    interface->altsetting     = malloc(sizeof(*interface->altsetting) * max_altsetting);

    if (!interface->altsetting) {
        usbprintk("couldn't malloc interface->altsetting\n");
        return -1;
    }

    /* Drivers look at the first setting even if the device didn't provide any */
    memset(interface->altsetting, 0, sizeof(*interface->altsetting) * max_altsetting);

    while (size > 0) {
        struct usb_interface_descriptor* d;

        header = (struct usb_descriptor_header*)buffer;
        if (size < USB_DT_INTERFACE_SIZE ||
            header->bLength < USB_DT_INTERFACE_SIZE || header->bLength > size) {
            usbprintk("invalid interface descriptor\n");
            return -1;
        }

        if (interface->num_altsetting >= max_altsetting) {
            struct usb_host_interface* ptr;
            int                        oldmas;

            oldmas = max_altsetting;
            max_altsetting += USB_ALTSETTINGALLOC;
            if (max_altsetting > USB_MAXALTSETTING) {
                usbprintk("too many alternate settings (incr %d max %d)\n",
                          USB_ALTSETTINGALLOC, USB_MAXALTSETTING);
                return -1;
            }

            ptr = malloc(sizeof(*ptr) * max_altsetting);
            if (ptr == NULL) {
                usbprintk("couldn't malloc interface->altsetting\n");
                return -1;
            }
            memcpy(ptr, interface->altsetting, sizeof(*interface->altsetting) * oldmas);
            free(interface->altsetting);
            interface->altsetting = ptr;
        }

        ifp           = interface->altsetting + interface->num_altsetting;
        ifp->endpoint = NULL;
        interface->num_altsetting++;

        memcpy(ifp, buffer, USB_DT_INTERFACE_SIZE);

        /* Skip over the interface */
        buffer += ifp->desc.bLength;
        parsed += ifp->desc.bLength;
        size -= ifp->desc.bLength;

        numskipped = 0;

        /* Skip over any interface, class or vendor descriptors */
        while (size >= sizeof(struct usb_descriptor_header)) {
            header = (struct usb_descriptor_header*)buffer;

            if ((header->bLength > size) || (header->bLength < 2)) {
                usbprintk("invalid descriptor length of %d\n", header->bLength);
                return -1;
            }

            /* If we find another "proper" descriptor then we're done  */
            if ((header->bDescriptorType == USB_DT_INTERFACE) ||
                (header->bDescriptorType == USB_DT_ENDPOINT) ||
                (header->bDescriptorType == USB_DT_CONFIG) ||
                (header->bDescriptorType == USB_DT_DEVICE)) {
                break;
            }

            numskipped++;

            buffer += header->bLength;
            parsed += header->bLength;
            size -= header->bLength;
        }

        if (numskipped) {
            usbprintk("skipped %d class/vendor specific interface descriptors\n", numskipped);
        }

        /* Did we hit an unexpected descriptor? */
        header = (struct usb_descriptor_header*)buffer;
        if ((size >= sizeof(struct usb_descriptor_header)) &&
            ((header->bDescriptorType == USB_DT_CONFIG) ||
             (header->bDescriptorType == USB_DT_DEVICE))) {
            ifp->desc.bNumEndpoints = 0; /* None were read */
            return parsed;
        }

        if (ifp->desc.bNumEndpoints > USB_MAXENDPOINTS) {
            usbprintk("too many endpoints\n");
            return -1;
        }

        ifp->endpoint = (struct usb_host_endpoint*)
            malloc(ifp->desc.bNumEndpoints *
                   sizeof(struct usb_host_endpoint));
        if (!ifp->endpoint) {
            usbprintk("out of memory\n");
            return -1;
        }

        memset(ifp->endpoint, 0, ifp->desc.bNumEndpoints * sizeof(struct usb_host_endpoint));

        for (i = 0; i < ifp->desc.bNumEndpoints; i++) {
            header = (struct usb_descriptor_header*)buffer;

            /* Fewer endpoints than announced. An empty entry would be taken
             * for endpoint 0 and break the control transfers. */
            if (size < sizeof(struct usb_descriptor_header) ||
                header->bDescriptorType != USB_DT_ENDPOINT) {
                usbprintk("only %d endpoints out of %d\n", i, ifp->desc.bNumEndpoints);
                ifp->desc.bNumEndpoints = i;
                break;
            }

            retval = usb_parse_endpoint(ifp->endpoint + i, buffer, size);
            if (retval < 0) {
                return retval;
            }

            buffer += retval;
            parsed += retval;
            size -= retval;
        }

        /* We check to see if it's an alternate to this one */
        d = (struct usb_interface_descriptor*)buffer;
        if (size < USB_DT_INTERFACE_SIZE || d->bDescriptorType != USB_DT_INTERFACE || !d->bAlternateSetting) {
            return parsed;
        }
    }

    return parsed;
}

/* The size is the one of the buffer. The total length in it could be another one than when it was allocated. */
static int usb_parse_configuration(struct usb_host_config* config, uint8_t* buffer, int size) {
    int                           i, retval;
    struct usb_descriptor_header* header;

    if (size < USB_DT_CONFIG_SIZE) {
        usbprintk("config descriptor too short\n");
        return -1;
    }
    memcpy(&config->desc, buffer, USB_DT_CONFIG_SIZE);

    if (config->desc.bLength < USB_DT_CONFIG_SIZE || config->desc.bLength > size) {
        usbprintk("invalid config descriptor length of %d\n", config->desc.bLength);
        return -1;
    }

    if (config->desc.bNumInterfaces > USB_MAXINTERFACES) {
        usbprintk("too many interfaces\n");
        return -1;
    }

    config->interface = (struct usb_interface*)
        malloc(config->desc.bNumInterfaces *
               sizeof(struct usb_interface));
    usbprintk("malloc IF %p, numif %i\n", config->interface, config->desc.bNumInterfaces);
    if (!config->interface) {
        usbprintk("out of memory\n");
        return -1;
    }

    memset(config->interface, 0,
           config->desc.bNumInterfaces * sizeof(struct usb_interface));

    buffer += config->desc.bLength;
    size -= config->desc.bLength;

    for (i = 0; i < config->desc.bNumInterfaces; i++) {
        int numskipped;

        /* Skip over the rest of the Class Specific or Vendor */
        /*  Specific descriptors */
        numskipped = 0;
        while (size >= sizeof(struct usb_descriptor_header)) {
            header = (struct usb_descriptor_header*)buffer;

            if ((header->bLength > size) || (header->bLength < 2)) {
                usbprintk("invalid descriptor length of %d\n", header->bLength);
                return -1;
            }

            /* If we find another "proper" descriptor then we're done  */
            if ((header->bDescriptorType == USB_DT_ENDPOINT) ||
                (header->bDescriptorType == USB_DT_INTERFACE) ||
                (header->bDescriptorType == USB_DT_CONFIG) ||
                (header->bDescriptorType == USB_DT_DEVICE)) {
                break;
            }

            usbprintk("skipping descriptor 0x%X\n", header->bDescriptorType);
            numskipped++;

            buffer += header->bLength;
            size -= header->bLength;
        }
        if (numskipped) {
            usbprintk("skipped %d class/vendor specific endpoint descriptors\n", numskipped);
        }

        retval = usb_parse_interface(config->interface + i, buffer, size);
        if (retval < 0) {
            return retval;
        }

        buffer += retval;
        size -= retval;
    }

    return size;
}

// used when the device is freed
void usb_destroy_configuration(struct usb_device* dev) {
    int c, i, j;

    if (!dev->config) {
        return;
    }

    for (c = 0; c < dev->descriptor.bNumConfigurations; c++) {
        struct usb_host_config* cf = &dev->config[c];

        if (!cf->interface) {
            break;
        }

        for (i = 0; i < cf->desc.bNumInterfaces; i++) {
            struct usb_interface* ifp =
                &cf->interface[i];

            if (!ifp->altsetting) {
                break;
            }

            for (j = 0; j < ifp->num_altsetting; j++) {
                struct usb_host_interface* as =
                    &ifp->altsetting[j];

                if (!as->endpoint) {
                    break;
                }

                free(as->endpoint);
            }

            free(ifp->altsetting);
        }
        free(cf->interface);
    }
    free(dev->config);
}


// used by usb_new_device()
int usb_get_configuration(struct usb_device* dev) {
    int                           result;
    uint32_t                      cfgno, length;
    uint8_t*                      buffer;
    uint8_t*                      bigbuffer;
    struct usb_config_descriptor* desc;

    if (dev->descriptor.bNumConfigurations > USB_MAXCONFIG) {
        usbprintk("too many configurations\n");
        return -EINVAL;
    }

    if (dev->descriptor.bNumConfigurations < 1) {
        usbprintk("not enough configurations\n");
        return -EINVAL;
    }

    dev->config = (struct usb_host_config*)
        malloc(dev->descriptor.bNumConfigurations *
               sizeof(struct usb_host_config));
    if (!dev->config) {
        usbprintk("out of memory\n");
        return -ENOMEM;
    }
    memset(dev->config, 0, dev->descriptor.bNumConfigurations * sizeof(struct usb_host_config));

    buffer = malloc(8);
    if (!buffer) {
        usbprintk("unable to allocate memory for configuration descriptors\n");
        return -ENOMEM;
    }
    desc = (struct usb_config_descriptor*)buffer;

    for (cfgno = 0; cfgno < dev->descriptor.bNumConfigurations; cfgno++) {
        /* We grab the first 8 bytes so we know how long the whole */
        /*  configuration is */
        result = usb_get_descriptor(dev, USB_DT_CONFIG, cfgno, buffer, 8);
        if (result < 8) {
            if (result < 0) {
                usbprintk("unable to get descriptor\n");
            } else {
                usbprintk("config descriptor too short (expected %i, got %i)\n", 8, result);
                result = -EINVAL;
            }
            goto err;
        }

        /* Get the full buffer */
        length    = desc->wTotalLength;

        bigbuffer = malloc(length);
        if (!bigbuffer) {
            usbprintk("unable to allocate memory for configuration descriptors\n");
            result = -ENOMEM;
            goto err;
        }

        /* Now that we know the length, get the whole thing */
        result = usb_get_descriptor(dev, USB_DT_CONFIG, cfgno, bigbuffer, length);
        if (result < 0) {
            usbprintk("couldn't get all of config descriptors\n");
            free(bigbuffer);
            goto err;
        }

        if (result < length) {
            usbprintk("config descriptor too short (expected %i, got %i)\n", length, result);
            result = -EINVAL;
            free(bigbuffer);
            goto err;
        }

        result = usb_parse_configuration(&dev->config[cfgno], bigbuffer, length);
        free(bigbuffer);
        if (result > 0) {
            usbprintk("descriptor data left\n");
        } else if (result < 0) {
            result = -EINVAL;
            goto err;
        }
    }

    free(buffer);
    return 0;
err:
    /* usb_destroy_configuration() releases what was allocated so far */
    free(buffer);
    return result;
}
