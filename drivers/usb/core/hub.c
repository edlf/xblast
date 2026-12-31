// SPDX-License-Identifier: GPL-2.0-only

/*
 * USB hub driver.
 *
 * (C) Copyright 1999 Linus Torvalds
 * (C) Copyright 1999 Johannes Erdfelt
 * (C) Copyright 1999 Gregory P. Smith
 * (C) Copyright 2001 Brad Hards (bhards@bigpond.net.au)
 *
 */
#include "hub.h"
#include "hcd.h"
#include "string.h"
#include "usb.h"
#include <stdlib.h>

/*
 * Ports count from 0 here, like the children of a device. The hub itself and
 * the messages count from 1.
 */

/* In milliseconds */
#define HUB_TIMEOUT          1000
#define HUB_SHORT_RESET_TIME 10
#define HUB_LONG_RESET_TIME  200
#define HUB_RESET_TIMEOUT    500

#define HUB_RESET_TRIES 5
#define HUB_PROBE_TRIES 2

/* Transfers of its interrupt endpoint that can fail in a row before the hub gets a reset */
#define HUB_MAX_ERRORS 10

static LIST_HEAD(hub_event_list); /* The hubs that usb_hub_events() has to look at */

static void hub_schedule_events(struct usb_hub* hub) {
    if (list_empty(&hub->event_list)) {
        list_add(&hub->event_list, &hub_event_list);
    }
}

static int hub_get_descriptor(struct usb_device* dev, void* data, int size) {
    return usb_control_msg(dev, usb_rcvctrlpipe(dev, 0),
                           USB_REQ_GET_DESCRIPTOR, USB_DIR_IN | USB_RT_HUB,
                           USB_DT_HUB << 8, 0, data, size, USB_CTRL_GET_TIMEOUT);
}

static int hub_clear_feature(struct usb_device* dev, int feature) {
    return usb_control_msg(dev, usb_sndctrlpipe(dev, 0),
                           USB_REQ_CLEAR_FEATURE, USB_RT_HUB, feature, 0, NULL, 0, HUB_TIMEOUT);
}

static int port_clear_feature(struct usb_device* dev, int port, int feature) {
    return usb_control_msg(dev, usb_sndctrlpipe(dev, 0),
                           USB_REQ_CLEAR_FEATURE, USB_RT_PORT, feature, port + 1, NULL, 0, HUB_TIMEOUT);
}

static int port_set_feature(struct usb_device* dev, int port, int feature) {
    return usb_control_msg(dev, usb_sndctrlpipe(dev, 0),
                           USB_REQ_SET_FEATURE, USB_RT_PORT, feature, port + 1, NULL, 0, HUB_TIMEOUT);
}

/* Returns 0 or a negative error number */
static int get_status(struct usb_device* dev, uint8_t recipient, int index, uint16_t* status, uint16_t* change) {
    struct usb_hub* hub    = usb_get_intfdata(dev->actconfig->interface);
    int             length = usb_control_msg(dev, usb_rcvctrlpipe(dev, 0),
                                             USB_REQ_GET_STATUS, USB_DIR_IN | recipient, 0, index,
                                             &hub->status, sizeof(hub->status), USB_CTRL_GET_TIMEOUT);

    if (length < (int)sizeof(hub->status)) {
        usbprintk("can't get the status of port %d (%d)\n", index, length); // 0 = the hub
        return length < 0 ? length : -EIO;
    }

    *status = hub->status.status;
    *change = hub->status.change;
    return 0;
}

static int hub_get_status(struct usb_device* dev, uint16_t* status, uint16_t* change) {
    return get_status(dev, USB_RT_HUB, 0, status, change);
}

static int port_get_status(struct usb_device* dev, int port, uint16_t* status, uint16_t* change) {
    return get_status(dev, USB_RT_PORT, port + 1, status, change);
}

/* The interrupt endpoint of a hub said that something changed, or failed */
static void hub_status_received(struct urb* urb) {
    struct usb_hub* hub = urb->context;
    int             result;

    if (urb->status == -ENOENT || urb->status == -ESHUTDOWN) {
        return; // Unlinked, the hub is going away or getting a reset
    }

    if (urb->status == 0) {
        hub->nerrors = 0;
        hub_schedule_events(hub);
    } else {
        usbprintk("transfer --> %d\n", urb->status);
        hub->nerrors++;
        if (hub->nerrors >= HUB_MAX_ERRORS && hub->error == 0) {
            hub->nerrors = 0;
            hub->error   = urb->status;
            hub_schedule_events(hub);
        }
    }

    result = usb_submit_urb(urb);
    /* The last two mean that it's going away */
    if (result != 0 && result != -ENODEV && result != -ESHUTDOWN) {
        usbprintk("resubmit --> %d\n", result);
        /* It stalled for example. It couldn't tell about changes anymore, so it has to be reset. */
        hub->error = result;
        hub_schedule_events(hub);
    }
}

static void hub_power_on(const struct usb_hub* hub) {
    struct usb_device* dev = interface_to_usbdev(hub->intf);

    for (int i = 0; i < dev->maxchild; i++) {
        port_set_feature(dev, i, USB_PORT_FEAT_POWER);
    }
    usb_wait(hub->descriptor.bPwrOn2PwrGood * 2, NULL);
}

static int hub_configure(struct usb_hub* hub, const struct usb_endpoint_descriptor* endpoint) {
    struct usb_device* dev = interface_to_usbdev(hub->intf);
    uint16_t           status, change;
    uint32_t           pipe;
    int                length, result;

    /* It depends on the number of ports, most hubs return less */
    length = hub_get_descriptor(dev, &hub->descriptor, sizeof(hub->descriptor));
    if (length < (int)offsetof(struct usb_hub_descriptor, DeviceRemovable)) {
        usbprintk("can't read the hub descriptor (%d)\n", length);
        return length < 0 ? length : -EIO;
    }
    if (hub->descriptor.bNbrPorts > USB_MAXCHILDREN) {
        usbprintk("too many ports: %d\n", hub->descriptor.bNbrPorts);
        return -ENODEV;
    }
    dev->maxchild = hub->descriptor.bNbrPorts;

    result        = hub_get_status(dev, &status, &change);
    if (result < 0) {
        return result;
    }
    usbprintk("%d ports, %d ms to power on, %d mA, characteristics 0x%x, status 0x%x\n", dev->maxchild,
              hub->descriptor.bPwrOn2PwrGood * 2, hub->descriptor.bHubContrCurrent, hub->descriptor.wHubCharacteristics, status);

    hub->urb = usb_alloc_urb();
    if (!hub->urb) {
        return -ENOMEM;
    }

    pipe   = usb_rcvintpipe(dev, endpoint->bEndpointAddress);
    length = usb_maxpacket(dev, pipe, usb_pipeout(pipe));
    if (length > sizeof(hub->changes)) {
        length = sizeof(hub->changes);
    }
    usb_fill_int_urb(hub->urb, dev, pipe, hub->changes, length, hub_status_received,
                     hub, endpoint->bInterval);
    result = usb_submit_urb(hub->urb);
    if (result < 0) {
        usbprintk("can't use the interrupt endpoint (%d)\n", result);
        return result;
    }

    hub_power_on(hub);
    return 0;
}

static void hub_disconnect(struct usb_interface* intf) {
    struct usb_hub* hub = usb_get_intfdata(intf);

    usb_set_intfdata(intf, NULL);

    if (hub->urb) {
        usb_unlink_urb(hub->urb);
        usb_free_urb(hub->urb);
    }
    list_del_init(&hub->event_list);
    free(hub);
}

static int hub_probe(struct usb_interface* intf, const struct usb_device_id* id) {
    const struct usb_host_interface*      setting  = &intf->altsetting[0];
    const struct usb_endpoint_descriptor* endpoint = usb_find_int_endpoint(setting, USB_DIR_IN);
    struct usb_hub*                       hub;

    /* Some hubs have a subclass of 1. It isn't defined, but works. */
    if (setting->desc.bInterfaceSubClass > 1 || setting->desc.bNumEndpoints != 1 || endpoint == NULL) {
        usbprintk("bad descriptor, ignoring hub\n");
        return -EIO;
    }
    /* It's the only interface of a real one, get_status() relies on it */
    if (intf != interface_to_usbdev(intf)->actconfig->interface) {
        usbprintk("not the first interface, ignoring hub\n");
        return -EIO;
    }

    hub = calloc(1, sizeof(*hub));
    if (!hub) {
        return -ENOMEM;
    }

    INIT_LIST_HEAD(&hub->event_list);
    hub->intf = intf;
    usb_set_intfdata(intf, hub);

    if (hub_configure(hub, endpoint) < 0) {
        hub_disconnect(intf);
        return -ENODEV;
    }
    return 0;
}

typedef enum {
    RESET_DONE,
    RESET_FAILED,
    RESET_DISCONNECTED,
} reset_result;

/* Also finds out the speed of the device */
static reset_result port_wait_reset(struct usb_device* hub, int port, struct usb_device* dev, int delay) {
    uint16_t status, change;

    for (int waited = 0; waited < HUB_RESET_TIMEOUT; waited += delay) {
        usb_wait(delay, NULL);

        if (port_get_status(hub, port, &status, &change) < 0) {
            return RESET_FAILED;
        }
        if (!(status & USB_PORT_STAT_CONNECTION)) {
            return RESET_DISCONNECTED;
        }
        if (change & USB_PORT_STAT_C_CONNECTION) {
            return RESET_FAILED; // It could be another device now
        }
        if (!(status & USB_PORT_STAT_RESET) && (status & USB_PORT_STAT_ENABLE)) {
            dev->speed = status & USB_PORT_STAT_LOW_SPEED ? USB_SPEED_LOW : USB_SPEED_FULL;
            return RESET_DONE;
        }

        /* A slow device, don't ask that often anymore */
        if (waited >= 2 * HUB_SHORT_RESET_TIME) {
            delay = HUB_LONG_RESET_TIME;
        }
    }
    return RESET_FAILED;
}

static reset_result port_reset(struct usb_device* hub, int port, struct usb_device* dev, int delay) {
    for (int i = 0; i < HUB_RESET_TRIES; i++) {
        reset_result result;

        port_set_feature(hub, port, USB_PORT_FEAT_RESET);
        result = port_wait_reset(hub, port, dev, delay);
        if (result != RESET_FAILED) {
            port_clear_feature(hub, port, USB_PORT_FEAT_C_RESET);
            dev->state = result == RESET_DONE ? USB_STATE_DEFAULT : USB_STATE_NOTATTACHED;
            return result;
        }

        usbprintk("port %d not enabled, trying reset again...\n", port + 1);
        delay = HUB_LONG_RESET_TIME;
    }

    usbprintk("Cannot enable port %i.  Maybe the USB cable is bad?\n", port + 1);
    return RESET_FAILED;
}

static void port_disable(struct usb_device* hub, int port) {
    port_clear_feature(hub, port, USB_PORT_FEAT_ENABLE);
}

/* The port of its hub that a device is connected to, -1 if it isn't there anymore */
static int find_port(const struct usb_device* dev) {
    for (int i = 0; i < dev->parent->maxchild; i++) {
        if (dev->parent->children[i] == dev) {
            return i;
        }
    }
    return -1;
}

/* Resets a device and restores its address and configuration. If that fails, it
 * has to be disconnected.
 */
static int usb_reset_device(struct usb_device* dev) {
    struct usb_device_descriptor descriptor;
    const int                    port = dev->parent != NULL ? find_port(dev) : -1;
    int                          result;

    if (port < 0) {
        return -ENODEV; // The root hub, or already gone
    }

    if (port_reset(dev->parent, port, dev, HUB_SHORT_RESET_TIME) != RESET_DONE) {
        port_disable(dev->parent, port);
        return -ENODEV;
    }

    result = usb_set_address(dev);
    if (result < 0) {
        usbprintk("USB device not accepting its address (%d)\n", result);
        port_disable(dev->parent, port);
        return result;
    }
    usb_wait(10, NULL); /* Let the SET_ADDRESS settle */

    /* It has to be the same device as before. Its configuration can't be
     * replaced here, the driver still uses it.
     */
    result = usb_get_descriptor(dev, USB_DT_DEVICE, 0, &descriptor, sizeof(descriptor));
    if (result < 0 || memcmp(&dev->descriptor, &descriptor, sizeof(descriptor)) != 0) {
        usbprintk("device %s changed or can't be read (%d)\n", dev->devpath, result);
        return -ENODEV;
    }

    return usb_set_configuration(dev, dev->actconfig->desc.bConfigurationValue);
}

/* Everything connected to it is set up again afterwards */
static int hub_reset(struct usb_hub* hub) {
    struct usb_device* dev = interface_to_usbdev(hub->intf);
    int                result;

    for (int i = 0; i < dev->maxchild; i++) {
        usb_disconnect(&dev->children[i]);
    }

    usb_unlink_urb(hub->urb);
    result = usb_reset_device(dev);
    if (result == 0) {
        result = usb_submit_urb(hub->urb);
    }
    if (result < 0) {
        return result;
    }

    hub->nerrors = 0;
    hub->error   = 0;
    hub_power_on(hub);
    return 0;
}

/* USB 2.0 spec, 7.1.7.3 / fig 7-29:
 *
 * Between connect detection and reset signaling there must be a delay
 * of 100ms at least for debounce and power-settling. The corresponding
 * timer shall restart whenever the downstream port detects a disconnect.
 *
 * Checks every 25 ms, for up to 400 ms.
 */
#define HUB_DEBOUNCE_TIMEOUT 400
#define HUB_DEBOUNCE_STEP    25
#define HUB_DEBOUNCE_STABLE  4

/* Returns true once a device stays connected, false if there's none anymore */
static bool port_debounce(struct usb_device* hub, int port) {
    bool was_connected = false;
    int  stable_count  = 0;

    for (int waited = 0; waited < HUB_DEBOUNCE_TIMEOUT; waited += HUB_DEBOUNCE_STEP) {
        uint16_t status, change;
        bool     is_connected;

        usb_wait(HUB_DEBOUNCE_STEP, NULL);
        if (port_get_status(hub, port, &status, &change) < 0) {
            return false;
        }

        is_connected = (status & USB_PORT_STAT_CONNECTION) != 0;
        if (is_connected && was_connected) {
            stable_count++;
            if (stable_count == HUB_DEBOUNCE_STABLE) {
                return true;
            }
        } else {
            stable_count = 0;
        }
        was_connected = is_connected;

        if (change & USB_PORT_STAT_C_CONNECTION) {
            port_clear_feature(hub, port, USB_PORT_FEAT_C_CONNECTION);
        }
    }

    /* It never was stable for that long, but could still work */
    return was_connected;
}

/* Tells devices apart in debug messages. "2.3" is port 3 of the hub on port 2 of the console. */
static void set_device_path(struct usb_device* dev, int port) {
    if (dev->parent == usb_hcd.root_hub) {
        snprintf(dev->devpath, sizeof(dev->devpath), "%d", port + 1);
    } else {
        snprintf(dev->devpath, sizeof(dev->devpath), "%s.%d", dev->parent->devpath, port + 1);
    }
}

/* Sets up the device that was connected to a port */
static void port_connect(struct usb_device* hub, int port, bool is_low_speed) {
    /* Some low speed devices have problems with the quick delay. RHbug #23670 */
    int delay = is_low_speed ? HUB_LONG_RESET_TIME : HUB_SHORT_RESET_TIME;

    for (int i = 0; i < HUB_PROBE_TRIES; i++) {
        struct usb_device* dev = usb_alloc_dev(hub);

        if (!dev) {
            usbprintk("out of memory\n");
            break;
        }
        hub->children[port] = dev;
        dev->state          = USB_STATE_POWERED;

        if (port_reset(hub, port, dev, delay) != RESET_DONE) {
            hub->children[port] = NULL;
            usb_free_dev(dev);
            break;
        }

        usb_choose_address(dev);
        set_device_path(dev, port);
        usbprintk("new USB device %s, address %d\n", dev->devpath, dev->devnum);
        if (usb_new_device(dev) == 0) {
            return;
        }

        /* Only the endpoint for control transfers was used until now */
        hub->children[port] = NULL;
        usb_hcd_endpoint_disable(dev, 0);
        usb_free_dev(dev);
        delay = HUB_LONG_RESET_TIME;
    }

    port_disable(hub, port);
}

/* Something was plugged or unplugged, or has to be set up again */
static void port_connection_changed(struct usb_device* hub, int port, uint16_t status) {
    usbprintk("port %d, status %x, %s speed\n", port + 1, status, status & USB_PORT_STAT_LOW_SPEED ? "low" : "full");

    port_clear_feature(hub, port, USB_PORT_FEAT_C_CONNECTION);

    /* What was there before */
    usb_disconnect(&hub->children[port]);

    if (!(status & USB_PORT_STAT_CONNECTION)) {
        if (status & USB_PORT_STAT_ENABLE) {
            port_disable(hub, port);
        }
    } else if (port_debounce(hub, port)) {
        port_connect(hub, port, (status & USB_PORT_STAT_LOW_SPEED) != 0);
    } else {
        usbprintk("connect-debounce failed, port %d disabled\n", port + 1);
        port_disable(hub, port);
    }
}

static void port_handle_changes(struct usb_hub* hub, int port) {
    struct usb_device* dev = interface_to_usbdev(hub->intf);
    uint16_t           status, change;

    if (port_get_status(dev, port, &status, &change) < 0) {
        return;
    }

    if (change & USB_PORT_STAT_C_CONNECTION) {
        port_connection_changed(dev, port, status);
    } else if (change & USB_PORT_STAT_C_ENABLE) {
        port_clear_feature(dev, port, USB_PORT_FEAT_C_ENABLE);

        /* Hubs disable a port when there's interference, with badly shielded
         * devices for example. Set it up again. */
        if (!(status & USB_PORT_STAT_ENABLE) && (status & USB_PORT_STAT_CONNECTION) && dev->children[port]) {
            usbprintk("port %i disabled by hub (EMI?), re-enabling...\n", port + 1);
            port_connection_changed(dev, port, status);
        }
    }

    if (change & USB_PORT_STAT_C_SUSPEND) {
        port_clear_feature(dev, port, USB_PORT_FEAT_C_SUSPEND);
    }
    if (change & USB_PORT_STAT_C_OVERCURRENT) {
        usbprintk("over-current change on port %d\n", port + 1);
        port_clear_feature(dev, port, USB_PORT_FEAT_C_OVER_CURRENT);
        hub_power_on(hub);
    }
    if (change & USB_PORT_STAT_C_RESET) {
        port_clear_feature(dev, port, USB_PORT_FEAT_C_RESET);
    }
}

static void hub_handle_changes(struct usb_hub* hub) {
    struct usb_device* dev = interface_to_usbdev(hub->intf);
    uint16_t           status, change;

    if (hub_get_status(dev, &status, &change) < 0) {
        return;
    }
    if (change & HUB_CHANGE_LOCAL_POWER) {
        usbprintk("power change\n");
        hub_clear_feature(dev, C_HUB_LOCAL_POWER);
    }
    if (change & HUB_CHANGE_OVERCURRENT) {
        usbprintk("overcurrent change\n");
        usb_wait(500, NULL); /* Cool down */
        hub_clear_feature(dev, C_HUB_OVER_CURRENT);
        hub_power_on(hub);
    }
}

/* Handles devices being plugged and unplugged. To be called regularly. */
void usb_hub_events(void) {
    /* Always the first one of the list, the others can be gone after handling it. The rest is for the next time. */
    for (int i = 0; i < 5 && !list_empty(&hub_event_list); i++) {
        struct usb_hub*    hub = list_first_entry(&hub_event_list, struct usb_hub, event_list);
        struct usb_device* dev = interface_to_usbdev(hub->intf);

        list_del_init(&hub->event_list);

        if (hub->error) {
            usbprintk("resetting for error %d\n", hub->error);
            if (hub_reset(hub) < 0) {
                const int port = dev->parent != NULL ? find_port(dev) : -1;

                usbprintk("can't reset hub %s\n", dev->devpath);
                if (port >= 0) {
                    usb_disconnect(&dev->parent->children[port]);
                }
                continue;
            }
        }

        for (int port = 0; port < dev->maxchild; port++) {
            port_handle_changes(hub, port);
        }
        hub_handle_changes(hub);
    }
}

static const struct usb_device_id hub_id_table[] = {
    {.match_flags  = USB_DEVICE_ID_MATCH_DEV_CLASS,
     .bDeviceClass = USB_CLASS_HUB},
    {.match_flags     = USB_DEVICE_ID_MATCH_INT_CLASS,
     .bInterfaceClass = USB_CLASS_HUB},
    {}  /* Terminating entry */
};

static struct usb_driver hub_driver = {
    .name       = "hub",
    .probe      = hub_probe,
    .disconnect = hub_disconnect,
    .id_table   = hub_id_table,
};

void usb_hub_init(void) {
    usb_register(&hub_driver);
}
