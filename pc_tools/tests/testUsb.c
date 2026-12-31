// SPDX-License-Identifier: GPL-2.0-or-later

#include "damage.h"
#include "drivers/usb/core/hcd.h"
#include "drivers/usb/core/usb.h"
#include "drivers/usb/sys/BootUSB.h"
#include "drivers/usb/sys/xpad.h"
#include "gpu.h"
#include "ioports.h"
#include "memory_layout.h"
#include "tests.h"
#include <stdlib.h>

static uint32_t readRegister(uint32_t address);
static void     writeRegister(uint32_t value, uint32_t address);
static void*    allocate(uint32_t size, uint32_t alignment);
static void*    allocateCleared(uint32_t count, uint32_t size);
static void     release(void* memory);
static void     writeGPU(uint32_t offset, uint32_t value);
static int      getRandom(void);

static uint32_t starPicture[FB_SIZE / 4];

// All the USB code except for most drivers, and the screen saver, that waits for its input. It talks to the controller below. The makefile hides everything defined
// here from the other tests.
#undef readl
#undef writel
#define readl(address)          readRegister((uint32_t)(address))
#define writel(value, address)  writeRegister(value, (uint32_t)(address))
#define malloc(size)            allocate(size, 256)
#define calloc(count, size)     allocateCleared(count, size)
#define free(memory)            release(memory)
#define dma_address(memory)     ((uint32_t)(memory))
#define gpuWrite(offset, value) writeGPU(offset, value)
#define rand()                  getRandom()
#undef SCREEN_SAVER_START
#define SCREEN_SAVER_START        ((uint32_t)starPicture)
#define USB_STACK_SIZE            (512 * 1024) // The checks of the compiler need a lot more
#define IoInputByte(port)         0
#define IoOutputByte(port, value) ((void)(value))
#include "drivers/usb/core/config.c"
#include "drivers/usb/core/hcd.c"
#include "drivers/usb/core/hub.c"
#include "drivers/usb/core/message.c"
#include "drivers/usb/core/urb.c"
#include "drivers/usb/core/usb-debug.c"
#include "drivers/usb/core/usb.c"
#include "drivers/usb/host/ohci-dbg.c"
#include "drivers/usb/host/ohci-hcd.c"
#include "drivers/usb/host/ohci-hub.c"
#include "drivers/usb/host/ohci-mem.c"
#include "drivers/usb/host/ohci-q.c"
#include "drivers/usb/sys/BootUSB.c"
#include "drivers/usb/sys/risefall.c"
#include "drivers/usb/sys/usbkey.c"
#include "drivers/usb/sys/xpad.c"
#include "drivers/usb/sys/xremote.c"
#include "drivers/video/ScreenSaver.c"
#undef malloc
#undef calloc
#undef free

#define REGISTERS_ADDRESS  0xFED00000
#define REGISTER(name)     controller.registers[offsetof(struct ohci_regs, name) / 4]
#define PORT_COUNT         4
#define HUB_PORT_COUNT     2
#define HUB_PORT           (HUB_PORT_COUNT - 1)
#define POWER_DELAY_MS     50
#define RESET_TIME_US      10
#define PORT_RESET_TIME_US 10000
#define PORT_CHANGES       0x001F0000
#define CC_NOT_RESPONDING  5
#define CC_STALL           4
#define CC_UNDERRUN        9
#define SENT_MAX           32
#define BULK_ENDPOINT      5 // Of a device that gives back what it was sent
#define BULK_SIZE          (20 * 1024)

typedef enum {
    GAMEPAD_ORIGINAL,
    GAMEPAD_360,
    GAMEPAD_ONE,
} GamepadType;

typedef struct {
    uint8_t  address, newAddress;
    uint8_t  setup[8];
    uint32_t replyPosition;
    bool     isStalled[2];  // Interrupt endpoints, in and out
    uint32_t toggle[2][16]; // Of the next packet for each endpoint, a wrong one would be ignored
} Device;

static struct {
    uint32_t    registers[sizeof(struct ohci_regs) / 4];
    uint32_t    resetTime, portResetTime, powerTime;
    uint32_t    powerWait;       // From power to the first use of the root hub
    uint32_t    operationalWait; // From reset to operational
    uint32_t    doneList;
    bool        isDead;
    bool        isStuck;     // Its reset never ends
    bool        isFrozen;    // It doesn't do anything anymore, and doesn't tell
    bool        isGone;      // Nothing answers at its address
    struct ed*  lastEds[64]; // The ones it went through during the last frame, it may not be done with them
    int         lastEdCount;
    int         writes;
    int         transfersUntilDead; // 0 = never

    // A gamepad on the first port, or on the last port of a hub that is
    bool        isMute; // Never answers
    bool        hasHub;
    int         slowness, waited; // Frames that every part of a control transfer takes
    bool        hasStrings;       // Of the gamepad
    bool        hasShortStrings;
    bool        isUnnamed; // Copy of a gamepad with a vendor of 0
    bool        isAlsoHub; // The gamepad answers the requests for hubs too
    const void* config;    // Of the gamepad, NULL for the usual one
    uint32_t    configLength;
    uint32_t    firstLength; // Total length of the configuration at first, 0 if it doesn't change
    int         hubErrors;   // To answer the next transfers of its interrupt endpoint with
    int         hubErrorCode;
    uint32_t    hubReplyLimit; // Bytes of a hub descriptor or status, 0 = all
    bool        hasOtherHub;   // Its descriptor isn't the same anymore
    uint8_t     unreadable;    // Descriptor of the hub that it refuses to give, 0 = none
    int         hubResets;
    Device      hub, gamepad;
    uint32_t    hubPorts[HUB_PORT_COUNT]; // Status, and the changes in the upper half
    GamepadType type;
    uint32_t    product;      // Maker in the upper half, 0 for the one in the descriptor
    bool        hasNoOutput;  // Copy of a 360 gamepad without the endpoint for the ring
    bool        needsRequest; // Copy that doesn't start without the vendor request
    bool        stallsRequest;
    bool        isRequested, isPoweredOn;
    bool        announcesItself; // Ignores everything until it did
    bool        hasReport;
    uint32_t    reportLength;
    uint8_t     report[64];
    int         clearErrors; // Times it refuses to clear a stall
    int         clearCount;
    int         sentCount;
    uint32_t    sentLengths[SENT_MAX];
    uint8_t     sent[SENT_MAX][64]; // To the gamepad
    uint8_t     bulk[BULK_SIZE];
    uint32_t    bulkLength, bulkPosition;
    bool        isBulkWaiting;
} controller;

static uint32_t      now;         // In microseconds
static uint32_t      longestPoll; // The longest time the menus had to wait since newController(), in microseconds
static int           allocationCount;
static int           allocationsUntilFailure; // 0 = never

static const uint8_t deviceDescriptor[] = {18, USB_DT_DEVICE, 0x10, 0x01, 0, 0, 0, 8, 0x5E, 0x04, 0x89, 0x02, 0, 1, 0, 0, 0, 1};
static const uint8_t configDescriptor[] = {
    9, USB_DT_CONFIG, 25, 0, 1, 1, 0, 0x80, 50,
    9, USB_DT_INTERFACE, 0, 0, 1, 0x58, 0x42, 0, 0,
    7, USB_DT_ENDPOINT, 0x81, 3, 32, 0, 4};

// The first interface is the one with the buttons
static const uint8_t config360[] = {
    9, USB_DT_CONFIG, 58, 0, 2, 1, 0, 0xA0, 250,
    9, USB_DT_INTERFACE, 0, 0, 2, 0xFF, 0x5D, 0x01, 0,
    17, 0x21, 0, 1, 1, 0x25, 0x81, 0x14, 0, 0, 0, 0, 0x13, 0x01, 8, 0, 0,
    7, USB_DT_ENDPOINT, 0x81, 3, 32, 0, 4,
    7, USB_DT_ENDPOINT, 0x01, 3, 32, 0, 8,
    9, USB_DT_INTERFACE, 1, 0, 0, 0xFF, 0x5D, 0x03, 0};
static const uint8_t config360NoOutput[] = {
    9, USB_DT_CONFIG, 25, 0, 1, 1, 0, 0xA0, 250,
    9, USB_DT_INTERFACE, 0, 0, 1, 0xFF, 0x5D, 0x01, 0,
    7, USB_DT_ENDPOINT, 0x81, 3, 32, 0, 4};
// All the interfaces look the same. The second one is for sound and only has endpoints when it's used.
static const uint8_t configOne[] = {
    9, USB_DT_CONFIG, 87, 0, 3, 1, 0, 0xA0, 250,
    9, USB_DT_INTERFACE, 0, 0, 2, 0xFF, 0x47, 0xD0, 0,
    7, USB_DT_ENDPOINT, 0x02, 3, 64, 0, 4,
    7, USB_DT_ENDPOINT, 0x82, 3, 64, 0, 4,
    9, USB_DT_INTERFACE, 1, 0, 0, 0xFF, 0x47, 0xD0, 0,
    9, USB_DT_INTERFACE, 1, 1, 2, 0xFF, 0x47, 0xD0, 0,
    7, USB_DT_ENDPOINT, 0x03, 1, 228, 0, 1,
    7, USB_DT_ENDPOINT, 0x83, 1, 64, 0, 1,
    9, USB_DT_INTERFACE, 2, 0, 2, 0xFF, 0x47, 0xD0, 0,
    7, USB_DT_ENDPOINT, 0x04, 3, 64, 0, 4,
    7, USB_DT_ENDPOINT, 0x84, 3, 64, 0, 4};

// Same with a maker and a product. Some devices fill their strings with spaces.
static const uint8_t namedDeviceDescriptor[] = {18, USB_DT_DEVICE, 0x10, 0x01, 0, 0, 0, 8, 0x5E, 0x04, 0x89, 0x02, 0, 1, 1, 2, 0, 1};
static const uint8_t strings[][20]           = {
    {4, USB_DT_STRING, 0x09, 0x04},
    {14, USB_DT_STRING, 'A', 0, 'C', 0, 'M', 0, 'E', 0, ' ', 0, ' ', 0},
    {14, USB_DT_STRING, 'P', 0, 'a', 0, 'd', 0, ' ', 0, 0x42, 0x04, ' ', 0},
};

static const uint8_t hubDeviceDescriptor[] = {18, USB_DT_DEVICE, 0x10, 0x01, USB_CLASS_HUB, 0, 0, 8, 0x5E, 0x04, 0x88, 0x02, 0, 1, 0, 0, 0, 1};
static const uint8_t hubConfigDescriptor[] = {
    9, USB_DT_CONFIG, 25, 0, 1, 1, 0, 0x80, 50,
    9, USB_DT_INTERFACE, 0, 0, 1, USB_CLASS_HUB, 0, 0, 0,
    7, USB_DT_ENDPOINT, 0x81, 3, 1, 0, 12};
static const uint8_t hubDescriptor[] = {9, USB_DT_HUB, HUB_PORT_COUNT, 0, 0, 10, 0, 0, 0xFF};

// Used by the start and stop code

void                 UsbStorageInit(void) {}

uint32_t             getMS(void) {
    return now / 1000;
}

uint32_t getElapsedTimeSince(uint32_t start) {
    return getMS() - start;
}

// Aligned like the ones of the firmware
static void* allocate(uint32_t size, uint32_t alignment) {
    uint8_t* memory;
    void**   result;

    if (allocationsUntilFailure != 0 && --allocationsUntilFailure == 0) {
        return NULL;
    }
    memory     = malloc(size + alignment + sizeof(void*));
    result     = (void**)(((uint32_t)memory + sizeof(void*) + alignment - 1) & ~(alignment - 1));
    result[-1] = memory;
    allocationCount++;
    return result;
}

static void* allocateCleared(uint32_t count, uint32_t size) {
    void* const memory = allocate(count * size, 256);

    if (memory != NULL) {
        memset(memory, 0, count * size);
    }
    return memory;
}

static void release(void* memory) {
    if (memory != NULL) {
        allocationCount--;
        free(((void**)memory)[-1]);
    }
}

static const uint8_t* getReply(const Device* device, uint32_t* length) {
    static const uint8_t noStatus[4];
    const uint8_t* const setup = device->setup;
    const bool           isHub = device == &controller.hub;

    *length                    = 0;
    if (setup[0] == USB_DIR_IN && setup[1] == USB_REQ_GET_DESCRIPTOR) {
        if (setup[3] == USB_DT_DEVICE) {
            *length = sizeof(deviceDescriptor);
            if (!isHub && controller.product != 0) {
                static uint8_t other[sizeof(deviceDescriptor)];

                memcpy(other, deviceDescriptor, sizeof(other));
                other[7]  = 64; // Size of the packets of endpoint 0
                other[8]  = controller.product >> 16;
                other[9]  = controller.product >> 24;
                other[10] = controller.product;
                other[11] = controller.product >> 8;
                return other;
            }
            if (!isHub && controller.isUnnamed) {
                static uint8_t other[sizeof(deviceDescriptor)];

                memcpy(other, deviceDescriptor, sizeof(other));
                other[8] = other[9] = 0;
                other[10]           = 0xA5;
                other[11]           = 0xB1;
                return other;
            }
            if (isHub && controller.hasOtherHub) {
                static uint8_t other[sizeof(hubDeviceDescriptor)];

                memcpy(other, hubDeviceDescriptor, sizeof(other));
                other[12]++;
                return other;
            }
            return isHub ? hubDeviceDescriptor : controller.hasStrings ? namedDeviceDescriptor
                                                                       : deviceDescriptor;
        }
        if (setup[3] == USB_DT_STRING && !isHub && controller.hasStrings) {
            CHECK(setup[2] < 3);
            *length = setup[2] != 0 && controller.hasShortStrings ? 1 : strings[setup[2]][0];
            return strings[setup[2]];
        }
        if (setup[3] == USB_DT_CONFIG && !isHub && controller.config != NULL) {
            static uint8_t first[8];

            if (setup[6] == sizeof(first) && controller.firstLength != 0) {
                memcpy(first, controller.config, sizeof(first));
                first[2] = controller.firstLength;
                first[3] = controller.firstLength >> 8;
                *length  = sizeof(first);
                return first;
            }
            *length = controller.configLength;
            return controller.config;
        }
        if (setup[3] == USB_DT_CONFIG && !isHub && controller.type != GAMEPAD_ORIGINAL) {
            const uint8_t* const config = controller.type == GAMEPAD_ONE ? configOne : controller.hasNoOutput ? config360NoOutput
                                                                                                              : config360;

            *length                     = config[2];
            return config;
        }
        if (setup[3] == USB_DT_CONFIG) {
            *length = sizeof(configDescriptor);
            return isHub ? hubConfigDescriptor : configDescriptor;
        }
    }
    if (!isHub && setup[0] == 0xC1) {
        CHECK((controller.type == GAMEPAD_360 || controller.config != NULL) && setup[1] == 1 && setup[2] == 0 && setup[3] == 1 && setup[4] == 0 && setup[6] == 20);
        controller.isRequested = true;
        *length                = 20;
        return controller.report;
    }
    if ((isHub || controller.isAlsoHub) && setup[1] == USB_REQ_GET_DESCRIPTOR && setup[3] == USB_DT_HUB) {
        *length = controller.hubReplyLimit != 0 ? controller.hubReplyLimit : sizeof(hubDescriptor);
        return hubDescriptor;
    }
    if ((isHub || controller.isAlsoHub) && setup[1] == USB_REQ_GET_STATUS) {
        *length = controller.hubReplyLimit != 0 && controller.hubReplyLimit < setup[6] ? controller.hubReplyLimit : setup[6];
        if (setup[0] == (USB_DIR_IN | USB_RT_PORT)) {
            CHECK(setup[4] >= 1 && setup[4] <= HUB_PORT_COUNT);
            return (const uint8_t*)&controller.hubPorts[setup[4] - 1];
        }
        return noStatus;
    }
    return NULL;
}

// Requests without data are carried out by their status stage
static void finishRequest(Device* device) {
    const uint8_t* const setup = device->setup;
    uint32_t*            port;

    device->address = device->newAddress;
    if (setup[0] == USB_RECIP_ENDPOINT && setup[1] == USB_REQ_CLEAR_FEATURE) {
        const bool isOut  = (setup[4] & USB_DIR_IN) == 0;
        const int  number = setup[4] & USB_ENDPOINT_NUMBER_MASK;

        CHECK(setup[2] == 0 && device == &controller.gamepad);
        device->isStalled[isOut]      = false;
        device->toggle[isOut][number] = 0;
        controller.clearCount++;
    } else if (setup[0] == 0 && setup[1] == USB_REQ_SET_CONFIGURATION) {
        memset(device->toggle, 0, sizeof(device->toggle));
    }
    if (device != &controller.hub || setup[0] != USB_RT_PORT) {
        return;
    }
    CHECK(setup[4] >= 1 && setup[4] <= HUB_PORT_COUNT);
    port = &controller.hubPorts[setup[4] - 1];
    if (setup[1] == USB_REQ_CLEAR_FEATURE) {
        *port &= ~(1 << setup[2]);
    } else if (setup[1] == USB_REQ_SET_FEATURE && setup[2] == USB_PORT_FEAT_POWER) {
        *port |= RH_PS_PPS;
    } else if (setup[1] == USB_REQ_SET_FEATURE && setup[2] == USB_PORT_FEAT_RESET && (*port & USB_PORT_STAT_CONNECTION)) {
        *port |= USB_PORT_STAT_ENABLE | USB_PORT_STAT_C_RESET << 16;
        controller.gamepad.address = controller.gamepad.newAddress = 0;
    }
}

static Device* findDevice(uint32_t address) {
    if ((REGISTER(roothub.portstatus[0]) & RH_PS_PES) == 0) {
        return NULL;
    }
    if (controller.hasHub) {
        if (address == controller.hub.address) {
            return &controller.hub;
        }
        if ((controller.hubPorts[HUB_PORT] & USB_PORT_STAT_ENABLE) == 0) {
            return NULL;
        }
    }
    return address == controller.gamepad.address ? &controller.gamepad : NULL;
}

// What an interrupt endpoint has to say, NULL if nothing
static const uint8_t* getEvent(const Device* device, uint32_t* length) {
    static uint8_t changes;

    if (device == &controller.gamepad) {
        if (!controller.hasReport || (controller.needsRequest && !controller.isRequested)) {
            return NULL;
        }
        controller.hasReport = false;
        *length              = controller.reportLength;
        return controller.report;
    }

    changes = 0;
    for (int i = 0; i < HUB_PORT_COUNT; i++) {
        if (controller.hubPorts[i] >> 16) {
            changes |= 2 << i;
        }
    }
    *length = 1;
    return changes == 0 ? NULL : &changes;
}

// To the gamepad
static void receivePacket(const uint8_t* packet, uint32_t length) {
    CHECK(length <= 64 && controller.sentCount < SENT_MAX);
    if (controller.sentCount < SENT_MAX) {
        memcpy(controller.sent[controller.sentCount], packet, length);
        controller.sentLengths[controller.sentCount++] = length;
    }
    if (controller.type == GAMEPAD_ONE && packet[0] == 0x05 && packet[3] == 1 && packet[4] == 0 && !controller.announcesItself) {
        controller.isPoweredOn = true;
    }
}

// Same result as transfer()
static int transferBulk(struct td* td, uint32_t length, bool isOut) {
    if (controller.isBulkWaiting) {
        return -1;
    }
    CHECK(length <= 4096 && (td->hwINFO & TD_DP) == (isOut ? TD_DP_OUT : TD_DP_IN));
    if (isOut) {
        CHECK(controller.bulkLength + length <= BULK_SIZE);
        memcpy(&controller.bulk[controller.bulkLength], (const void*)td->hwCBP, length);
        controller.bulkLength += length;
    } else {
        const uint32_t left = controller.bulkLength - controller.bulkPosition;

        if (length > left) {
            memcpy((void*)td->hwCBP, &controller.bulk[controller.bulkPosition], left);
            controller.bulkPosition += left;
            td->hwCBP += left;
            return td->hwINFO & TD_R ? TD_CC_NOERROR : CC_UNDERRUN;
        }
        memcpy((void*)td->hwCBP, &controller.bulk[controller.bulkPosition], length);
        controller.bulkPosition += length;
    }
    td->hwCBP = 0;
    return TD_CC_NOERROR;
}

// Returns the condition code, or -1 if there's no answer yet
static int transfer(struct ed* ed, struct td* td) {
    const uint32_t endpoint = ed->hwINFO >> 7 & 0xF;
    const uint32_t length   = td->hwCBP == 0 ? 0 : td->hwBE - td->hwCBP + 1;
    Device* const  device   = findDevice(ed->hwINFO & 0x7F);
    const bool     isOut    = (ed->hwINFO & (ED_IN | ED_OUT)) == ED_OUT;
    const uint8_t* reply;
    uint32_t       replyLength;
    uint32_t       eventPosition = 0;
    uint32_t*      position      = &eventPosition;

    if (controller.isMute) {
        return -1;
    }
    if (device == NULL) {
        return CC_NOT_RESPONDING;
    }
    if (endpoint == 0) {
        position = &device->replyPosition;
    }

    if (endpoint == 0 && controller.waited++ < controller.slowness) {
        return -1;
    }
    controller.waited = endpoint == 0 ? 0 : controller.waited;
    if (endpoint != 0 && device->isStalled[isOut]) {
        return CC_STALL;
    }
    if (endpoint == BULK_ENDPOINT) {
        const int code = transferBulk(td, length, isOut);

        if (code == TD_CC_NOERROR) {
            CHECK((ed->hwHeadP & ED_C) == device->toggle[isOut][endpoint]);
            device->toggle[isOut][endpoint] ^= ED_C;
        }
        return code;
    }
    if (endpoint != 0 && isOut) {
        CHECK(device == &controller.gamepad && !controller.hasNoOutput);
        CHECK(controller.config != NULL || endpoint == (controller.type == GAMEPAD_ONE ? 2 : 1));
        CHECK((td->hwINFO & TD_DP) == TD_DP_OUT);
        CHECK((ed->hwHeadP & ED_C) == device->toggle[1][endpoint]);
        device->toggle[1][endpoint] ^= ED_C;
        receivePacket((const uint8_t*)td->hwCBP, length);
        td->hwCBP = 0;
        return TD_CC_NOERROR;
    }
    if (endpoint != 0 && device == &controller.hub && controller.hubErrors > 0) {
        controller.hubErrors--;
        return controller.hubErrorCode != 0 ? controller.hubErrorCode : CC_NOT_RESPONDING;
    }
    if (endpoint != 0) {
        CHECK(device != &controller.gamepad || controller.config != NULL || endpoint == (controller.type == GAMEPAD_ONE ? 2 : 1));
        reply = getEvent(device, &replyLength);
        if (reply == NULL) {
            return -1;
        }
        CHECK((ed->hwHeadP & ED_C) == device->toggle[0][endpoint]);
        device->toggle[0][endpoint] ^= ED_C;
    } else if ((td->hwINFO & TD_DP) == TD_DP_SETUP) {
        CHECK(length == 8);
        memcpy(device->setup, (void*)td->hwCBP, 8);
        device->replyPosition = 0;
        if (device->setup[1] == USB_REQ_SET_ADDRESS) {
            device->newAddress = device->setup[2];
        }
        td->hwCBP = 0;
        return TD_CC_NOERROR;
    } else {
        if (length == 0 && device->setup[0] == USB_RECIP_ENDPOINT && controller.clearErrors > 0) {
            controller.clearErrors--;
            return CC_STALL;
        }
        if (length == 0) {
            finishRequest(device);
            return TD_CC_NOERROR;
        }
        if (device == &controller.hub && device->setup[1] == USB_REQ_GET_DESCRIPTOR && device->setup[3] == controller.unreadable) {
            return CC_STALL;
        }
        if (controller.stallsRequest && device->setup[0] == 0xC1) {
            return CC_STALL;
        }
        reply = getReply(device, &replyLength);
    }

    replyLength -= *position;
    if (replyLength >= length) {
        memcpy((void*)td->hwCBP, &reply[*position], length);
        *position += length;
        td->hwCBP = 0;
        return TD_CC_NOERROR;
    }
    memcpy((void*)td->hwCBP, &reply[*position], replyLength);
    *position += replyLength;
    td->hwCBP += replyLength;
    return td->hwINFO & TD_R ? TD_CC_NOERROR : CC_UNDERRUN;
}

// Returns true if there was something to do
static bool runList(uint32_t first) {
    bool isBusy = false;

    for (struct ed* ed = (struct ed*)first; ed != NULL; ed = (struct ed*)ed->hwNextED) {
        CHECK(controller.lastEdCount < 64);
        controller.lastEds[controller.lastEdCount++ % 64] = ed;
        while ((ed->hwINFO & ED_SKIP) == 0 && (ed->hwHeadP & ED_H) == 0 && (ed->hwHeadP & ~0xF) != ed->hwTailP) {
            struct td* const td = (struct td*)(ed->hwHeadP & ~0xF);
            int              code;

            isBusy = true;
            if (controller.transfersUntilDead != 0 && --controller.transfersUntilDead == 0) {
                controller.isDead = true;
                REGISTER(intrstatus) |= OHCI_INTR_UE;
                return isBusy;
            }
            code = transfer(ed, td);
            if (code < 0) {
                break;
            }
            td->hwINFO          = (td->hwINFO & 0x0FFFFFFF) | code << 28;
            ed->hwHeadP         = td->hwNextTD | (code != 0 ? ED_H : 0) | ((ed->hwHeadP & ED_C) ^ (code == 0 ? ED_C : 0));
            td->hwNextTD        = controller.doneList;
            controller.doneList = (uint32_t)td;
        }
    }
    return isBusy;
}

static void runFrame(void) {
    struct ohci_hcca* const hcca    = (struct ohci_hcca*)REGISTER(hcca);
    const uint32_t          control = REGISTER(control);

    if (controller.isDead || controller.isFrozen || controller.isGone || hcca == NULL || (control & OHCI_CTRL_HCFS) != OHCI_USB_OPER) {
        return;
    }
    for (int i = 0; i < controller.lastEdCount; i++) {
        (void)*(volatile uint32_t*)&controller.lastEds[i]->hwNextED; // Goes on from there
    }
    controller.lastEdCount = 0;
    hcca->frame_no++;
    REGISTER(intrstatus) |= OHCI_INTR_SF;
    if (control & OHCI_CTRL_PLE) {
        runList(hcca->int_table[hcca->frame_no % NUM_INTS]);
    }
    // It only looks at these when it was told that there's something, and forgets that once it doesn't find anything
    if ((control & OHCI_CTRL_CLE) && (REGISTER(cmdstatus) & OHCI_CLF) && !controller.isDead && !runList(REGISTER(ed_controlhead))) {
        REGISTER(cmdstatus) &= ~OHCI_CLF;
    }
    if ((control & OHCI_CTRL_BLE) && (REGISTER(cmdstatus) & OHCI_BLF) && !controller.isDead && !runList(REGISTER(ed_bulkhead))) {
        REGISTER(cmdstatus) &= ~OHCI_BLF;
    }
    if (controller.doneList != 0 && hcca->done_head == 0) {
        hcca->done_head     = controller.doneList;
        controller.doneList = 0;
        REGISTER(intrstatus) |= OHCI_INTR_WDH;
    }
}

void wait_us_blocking(uint32_t us) {
    const uint32_t frame = now / 1000;

    now += us;
    if (now / 1000 != frame) {
        runFrame();
    }
}

void wait_ms_blocking(uint32_t ms) {
    while (ms-- > 0) {
        wait_us_blocking(1000);
    }
}

static void plugIntoHub(bool isPlugged) {
    controller.hubPorts[HUB_PORT] = RH_PS_PPS | USB_PORT_STAT_C_CONNECTION << 16 | (isPlugged ? USB_PORT_STAT_CONNECTION : 0);
}

static uint32_t readRegister(uint32_t address) {
    const uint32_t offset = address - REGISTERS_ADDRESS;

    CHECK(offset < sizeof(controller.registers));
    if (controller.isGone) {
        return 0xFFFFFFFF;
    }
    if (offset == offsetof(struct ohci_regs, cmdstatus) && !controller.isStuck &&
        now - controller.resetTime >= RESET_TIME_US) {
        REGISTER(cmdstatus) &= ~OHCI_HCR;
    }
    if (offset == offsetof(struct ohci_regs, intrdisable)) {
        return REGISTER(intrenable);
    }
    if (offset == offsetof(struct ohci_regs, roothub.b) && controller.powerWait == 0) {
        controller.powerWait = now - controller.powerTime; // The root hub is being set up
    }
    if (offset == offsetof(struct ohci_regs, roothub.portstatus[0])) {
        uint32_t* const port = &REGISTER(roothub.portstatus[0]);

        if ((*port & RH_PS_PRS) && now - controller.portResetTime >= PORT_RESET_TIME_US) {
            *port = (*port & ~RH_PS_PRS) | RH_PS_PES | RH_PS_PRSC;
            if (controller.hasHub) {
                controller.hub.address = controller.hub.newAddress = 0;
                controller.hubResets++;
                memset(controller.hubPorts, 0, sizeof(controller.hubPorts));
                plugIntoHub(true);
            } else {
                controller.gamepad.address = controller.gamepad.newAddress = 0;
            }
        }
    }
    return controller.registers[offset / 4];
}

static void writeRegister(uint32_t value, uint32_t address) {
    const uint32_t offset = address - REGISTERS_ADDRESS;
    const uint32_t ports  = offsetof(struct ohci_regs, roothub.portstatus[0]);

    CHECK(offset < sizeof(controller.registers));
    if (controller.isGone) {
        return;
    }
    if (offset >= ports) {
        uint32_t* const port = &controller.registers[offset / 4];

        *port &= ~(value & PORT_CHANGES);
        if (value & RH_PS_CCS) {
            *port &= ~RH_PS_PES;
        }
        if ((value & RH_PS_PRS) && (*port & RH_PS_CCS)) {
            *port |= RH_PS_PRS;
            controller.portResetTime = now;
        }
        return;
    }

    controller.writes++;
    switch (offset) {
    case offsetof(struct ohci_regs, cmdstatus):
        if (value & OHCI_HCR) {
            REGISTER(control)      = OHCI_USB_SUSPEND;
            REGISTER(intrenable)   = 0;
            REGISTER(intrstatus)   = 0;
            REGISTER(hcca)         = 0;
            controller.resetTime   = now;
            controller.doneList    = 0;
            controller.lastEdCount = 0;
        }
        REGISTER(cmdstatus) |= value;
        break;
    case offsetof(struct ohci_regs, control):
        if ((value & OHCI_CTRL_HCFS) == OHCI_USB_OPER && (REGISTER(control) & OHCI_CTRL_HCFS) != OHCI_USB_OPER) {
            controller.operationalWait = now - controller.resetTime;
        }
        REGISTER(control) = value;
        break;
    case offsetof(struct ohci_regs, intrstatus):
        REGISTER(intrstatus) &= ~value;
        break;
    case offsetof(struct ohci_regs, intrenable):
        REGISTER(intrenable) |= value;
        break;
    case offsetof(struct ohci_regs, intrdisable):
        REGISTER(intrenable) &= ~value;
        break;
    case offsetof(struct ohci_regs, roothub.a):
        break;
    case offsetof(struct ohci_regs, roothub.status):
        if (value & RH_HS_LPSC) {
            controller.powerTime = now;
            controller.powerWait = 0;
        }
        break;
    default:
        controller.registers[offset / 4] = value;
        break;
    }
}

static void plug(bool isPlugged) {
    REGISTER(roothub.portstatus[0]) = RH_PS_PPS | RH_PS_CSC | (isPlugged ? RH_PS_CCS : 0);
}

static void newController(bool isPlugged) {
    memset(&controller, 0, sizeof(controller));
    REGISTER(roothub.a)     = POWER_DELAY_MS / 2 << 24 | PORT_COUNT;
    allocationCount         = 0;
    allocationsUntilFailure = 0;
    longestPoll             = 0;
    if (isPlugged) {
        plug(true);
    }
}

// What the main loop and the interrupt do
static void runFor(uint32_t ms) {
    while (ms-- > 0) {
        uint32_t start;

        wait_ms_blocking(1);
        start = now;
        USBGetEvents();
        USBPoll();
        if (now - start > longestPoll) {
            longestPoll = now - start;
        }
    }
}

static void report(const void* data, uint32_t length) {
    memset(controller.report, 0, sizeof(controller.report));
    memcpy(controller.report, data, length);
    controller.reportLength = length;
    controller.hasReport    = true;
    runFor(50);
    CHECK(!controller.hasReport || controller.needsRequest);
}

static void press(uint8_t pressure) {
    const uint8_t data[20] = {0, sizeof(data), 0, 0, pressure};

    report(data, sizeof(data));
}

static void stop(void) {
    const uint32_t start = now;

    CHECK(longestPoll <= 10 * 1000 || controller.isDead);

    BootStopUSB();
    CHECK(now - start < 500 * 1000);
    CHECK((REGISTER(intrenable) & OHCI_INTR_MIE) == 0);
    CHECK(xpad_num == 0);
    CHECK(allocationCount == 0);
    runFor(200); // Nothing may be used anymore
}

static void testStart(void) {
    startTest("USB: start, use and stop");
    newController(true);
    BootStartUSB();
    CHECK(controller.operationalWait < 2000);
    CHECK(controller.powerWait >= POWER_DELAY_MS * 1000);
    runFor(1000);
    CHECK(xpad_num == 1);
    press(200);
    CHECK(XPAD_current.keys[0] == 200);
    press(0);
    CHECK(XPAD_current.keys[0] == 0);
    stop();
}

static void testName(void) {
    startTest("USB: name of a device");
    for (int i = 0; i < 2; i++) {
        newController(true);
        controller.hasStrings = i == 1;
        BootStartUSB();
        runFor(1000);
        CHECK(xpad_num == 1);
        CHECK(strcmp(usb_hcd.root_hub->children[0]->name, i == 1 ? "Pad ? (ACME)" : "USB device 045e:0289") == 0);
        stop();
    }
}

static void testPlug(void) {
    startTest("USB: plug and unplug");
    newController(false);
    BootStartUSB();
    runFor(1000);
    CHECK(xpad_num == 0);
    for (int i = 0; i < 3; i++) {
        plug(true);
        runFor(2000);
        CHECK(xpad_num == 1);
        press(100);
        CHECK(XPAD_current.keys[0] == 100);
        plug(false);
        runFor(2000);
        CHECK(xpad_num == 0);
        CHECK(XPAD_current.keys[0] == 0);
    }
    stop();
}

static void testHub(void) {
    startTest("USB: gamepad on a hub");
    newController(false);
    controller.hasHub = true;
    plug(true);
    BootStartUSB();
    runFor(3000);
    CHECK(xpad_num == 1);
    press(150);
    CHECK(XPAD_current.keys[0] == 150);

    // Only the gamepad
    for (int i = 0; i < 2; i++) {
        plugIntoHub(false);
        runFor(2000);
        CHECK(xpad_num == 0);
        CHECK(XPAD_current.keys[0] == 0);
        plugIntoHub(true);
        runFor(2000);
        CHECK(xpad_num == 1);
        press(120 + i);
        CHECK(XPAD_current.keys[0] == 120 + i);
    }

    // The hub, with the gamepad on it
    for (int i = 0; i < 2; i++) {
        plug(false);
        runFor(2000);
        CHECK(xpad_num == 0);
        plug(true);
        runFor(4000);
        CHECK(xpad_num == 1);
        press(90 + i);
        CHECK(XPAD_current.keys[0] == 90 + i);
    }
    stop();
}

// It's reset after too many errors
static void testHubReset(void) {
    static const struct {
        bool    isOther;
        uint8_t unreadable;
    } hubs[] = {
        {false,             0},
        { true,             0},
        {false, USB_DT_DEVICE},
        { true, USB_DT_CONFIG},
    };

    startTest("USB: reset of a hub");
    for (int i = 0; i < sizeof(hubs) / sizeof(hubs[0]); i++) {
        newController(true);
        controller.hasHub = true;
        BootStartUSB();
        runFor(3000);
        CHECK(xpad_num == 1 && controller.hubResets == 1);

        controller.hubErrors   = 10;
        controller.hasOtherHub = hubs[i].isOther;
        controller.unreadable  = hubs[i].unreadable;
        runFor(5000);
        CHECK(controller.hubErrors == 0 && controller.hubResets == 2);
        CHECK(xpad_num == (i == 0)); // The hub isn't used anymore if something is wrong with it

        controller.unreadable = 0;
        plug(false);
        runFor(2000);
        CHECK(xpad_num == 0);
        plug(true);
        runFor(4000);
        CHECK(xpad_num == 1);
        press(70 + i);
        CHECK(XPAD_current.keys[0] == 70 + i);
        stop();
    }
}

static bool isState(uint8_t pad, uint8_t state, const char* keys) {
    for (int i = 0; i < sizeof(XPAD_current.keys); i++) {
        if (XPAD_current.keys[i] != (strchr(keys, "ABXYKW"[i]) != NULL ? 0xFF : 0)) {
            return false;
        }
    }
    return XPAD_current.pad == pad && XPAD_current.state == state;
}

static void startGamepad(GamepadType type, uint32_t product) {
    newController(true);
    controller.type    = type;
    controller.product = product;
}

static void test360(void) {
    static const struct {
        uint8_t     low, high;
        uint8_t     pad, state;
        const char* keys;
    } buttons[] = {
        {0x01, 0x00,    XPAD_PAD_UP,                0,       ""},
        {0x02, 0x00,  XPAD_PAD_DOWN,                0,       ""},
        {0x04, 0x00,  XPAD_PAD_LEFT,                0,       ""},
        {0x08, 0x00, XPAD_PAD_RIGHT,                0,       ""},
        {0x10, 0x00,              0, XPAD_STATE_START,       ""},
        {0x20, 0x00,              0,  XPAD_STATE_BACK,       ""},
        {0x40, 0x00,              0,  XPAD_STATE_LEFT,       ""},
        {0x80, 0x00,              0, XPAD_STATE_RIGHT,       ""},
        {0x00, 0x01,              0,                0,      "W"},
        {0x00, 0x02,              0,                0,      "K"},
        {0x00, 0x04,              0,                0,       ""}, // Guide
        {0x00, 0x10,              0,                0,      "A"},
        {0x00, 0x20,              0,                0,      "B"},
        {0x00, 0x40,              0,                0,      "X"},
        {0x00, 0x80,              0,                0,      "Y"},
        {0xFF, 0xFF,             15,               15, "ABXYKW"},
        {0x00, 0x00,              0,                0,       ""},
    };
    static const uint8_t ring[]      = {0x01, 0x03, 0x02};
    static const uint8_t analog[20]  = {0, 20, 0, 0, 0x12, 0xFE, 0x34, 0x12, 0x00, 0x80, 0xFF, 0x7F, 0xFF, 0xFF};
    static const uint8_t ringState[] = {0x01, 0x03, 0x0E};

    startTest("USB: Xbox 360 gamepad");
    for (int kind = 0; kind < 4; kind++) {
        startGamepad(GAMEPAD_360, 0x24C65300);
        controller.hasNoOutput   = kind == 1;
        controller.needsRequest  = kind == 2;
        controller.stallsRequest = kind == 3;
        BootStartUSB();
        runFor(1000);
        CHECK(xpad_num == 1);
        CHECK(controller.sentCount == (kind == 1 ? 0 : 1));
        CHECK(kind == 1 || (controller.sentLengths[0] == 3 && memcmp(controller.sent[0], ring, 3) == 0));
        CHECK(controller.isRequested == (kind != 3));

        for (int i = 0; i < sizeof(buttons) / sizeof(buttons[0]); i++) {
            const uint8_t data[20] = {0, 20, buttons[i].low, buttons[i].high};

            report(data, sizeof(data));
            CHECK(isState(buttons[i].pad, buttons[i].state, buttons[i].keys));
        }
        report(analog, sizeof(analog));
        CHECK(XPAD_current.trig_left == 0x12 && XPAD_current.trig_right == 0xFE);
        CHECK(XPAD_current.stick_left_x == 0x1234 && XPAD_current.stick_left_y == -32768);
        CHECK(XPAD_current.stick_right_x == 32767 && XPAD_current.stick_right_y == -1);
        report(ringState, sizeof(ringState)); // Not about the buttons
        CHECK(XPAD_current.trig_left == 0x12 && isState(0, 0, ""));
        CHECK(controller.sentCount == (kind == 1 ? 0 : 1));

        plug(false);
        runFor(1000);
        CHECK(xpad_num == 0 && XPAD_current.trig_left == 0);
        stop();
    }
}

// What the last start sent, as the types of the packets
static bool isSent(const char* types) {
    CHECK(controller.sentCount == strlen(types));
    for (int i = 0; i < controller.sentCount; i++) {
        if (types[i] - 'a' != controller.sent[i][0]) {
            return false;
        }
        CHECK(controller.sent[i][2] == i + 1); // Numbered
        CHECK(controller.sentLengths[i] >= 5);
    }
    return true;
}

static void testOne(void) {
    static const struct {
        uint8_t     low, high;
        uint8_t     pad, state;
        const char* keys;
    } buttons[] = {
        {0x04, 0x00,              0, XPAD_STATE_START,       ""},
        {0x08, 0x00,              0,  XPAD_STATE_BACK,       ""},
        {0x10, 0x00,              0,                0,      "A"},
        {0x20, 0x00,              0,                0,      "B"},
        {0x40, 0x00,              0,                0,      "X"},
        {0x80, 0x00,              0,                0,      "Y"},
        {0x00, 0x01,    XPAD_PAD_UP,                0,       ""},
        {0x00, 0x02,  XPAD_PAD_DOWN,                0,       ""},
        {0x00, 0x04,  XPAD_PAD_LEFT,                0,       ""},
        {0x00, 0x08, XPAD_PAD_RIGHT,                0,       ""},
        {0x00, 0x10,              0,                0,      "W"},
        {0x00, 0x20,              0,                0,      "K"},
        {0x00, 0x40,              0,  XPAD_STATE_LEFT,       ""},
        {0x00, 0x80,              0, XPAD_STATE_RIGHT,       ""},
        {0xFC, 0xFF,             15,               15, "ABXYKW"},
        {0x00, 0x00,              0,                0,       ""},
    };
    // By type: b = acknowledge, f = power, g = authentication, j = rumble, k = light
    static const struct {
        uint32_t    product;
        const char* sent;
    } products[] = {
        {0x045E0B12,   "fkg"}, // Series X|S
        {0x045E02EA,  "ffkg"},
        {0x045E0B00,  "ffkg"},
        {0x0E6F0165,  "bfkg"},
        {0x0F0D0067,  "bfkg"},
        {0x24C6541A, "fkgjj"},
        {0x24C6542A, "fkgjj"},
        {0x24C6543A, "fkgjj"},
    };
    static const uint8_t analog[18] = {0x20, 0, 9, 14, 0, 0, 0x48, 0x00, 0xFF, 0x03, 0x34, 0x12, 0x00, 0x80, 0xFF, 0x7F, 0xFF, 0xFF};
    static const uint8_t guide[]    = {0x07, 0x30, 0x77, 2, 1, 0x5B};
    static const uint8_t ack[]      = {0x01, 0x20, 0x77, 9, 0, 0x07, 0x20, 2, 0, 0, 0, 0, 0};
    static const uint8_t announce[] = {0x02, 0x20, 1, 28, 0x7E, 0xED, 0x81};
    static const uint8_t status[]   = {0x03, 0x20, 2, 4, 0x80, 0, 0, 0};

    startTest("USB: Xbox One and Series gamepads");
    for (int i = 0; i < sizeof(products) / sizeof(products[0]); i++) {
        startGamepad(GAMEPAD_ONE, products[i].product);
        BootStartUSB();
        runFor(1000);
        CHECK(xpad_num == 1); // Only one of the interfaces
        CHECK(controller.isPoweredOn);
        CHECK(isSent(products[i].sent));
        for (int j = 0; j < sizeof(buttons) / sizeof(buttons[0]); j++) {
            uint8_t data[64] = {0x20, 0, j, 44, buttons[j].low, buttons[j].high};

            report(data, j % 2 ? sizeof(data) : 18); // The longest ones fill the packet
            CHECK(isState(buttons[j].pad, buttons[j].state, buttons[j].keys));
        }
        stop();
    }

    startGamepad(GAMEPAD_ONE, 0x045E02DD);
    BootStartUSB();
    runFor(1000);
    report(analog, sizeof(analog));
    CHECK(XPAD_current.trig_left == 0x12 && XPAD_current.trig_right == 0xFF);
    CHECK(XPAD_current.stick_left_x == 0x1234 && XPAD_current.stick_left_y == -32768);
    CHECK(XPAD_current.stick_right_x == 32767 && XPAD_current.stick_right_y == -1);
    report(status, sizeof(status));
    report(analog, 17); // Cut short
    CHECK(XPAD_current.trig_left == 0x12 && isSent("fkg"));

    // Repeated by the gamepad until it's acknowledged
    controller.sentCount = 0;
    for (int i = 1; i <= 3; i++) {
        report(guide, sizeof(guide));
        CHECK(controller.sentCount == i && controller.sentLengths[i - 1] == sizeof(ack) && memcmp(controller.sent[i - 1], ack, sizeof(ack)) == 0);
    }
    CHECK(XPAD_current.trig_left == 0x12);

    // It already works, no need to start again
    controller.sentCount = 0;
    report(announce, sizeof(announce));
    CHECK(controller.sentCount == 0);
    for (int i = 0; i < 3; i++) {
        plug(false);
        runFor(1000);
        CHECK(xpad_num == 0 && XPAD_current.trig_left == 0);
        controller.sentCount   = 0;
        controller.isPoweredOn = false;
        plug(true);
        runFor(2000);
        CHECK(xpad_num == 1 && controller.isPoweredOn && isSent("fkg"));
    }
    stop();

    // One that wasn't ready for the first packets
    startGamepad(GAMEPAD_ONE, 0x366C0005);
    controller.announcesItself = true;
    BootStartUSB();
    runFor(1000);
    CHECK(!controller.isPoweredOn);
    controller.announcesItself = false;
    report(announce, sizeof(announce));
    CHECK(controller.isPoweredOn && isSent("fkgfkg"));
    report(announce, sizeof(announce));
    CHECK(isSent("fkgfkg")); // Not forever
    stop();

    // On a hub, and unplugged or stopped at any time while it's starting
    for (int ms = 0; ms < 400; ms += 7) {
        startGamepad(GAMEPAD_ONE, 0x24C6543A);
        controller.hasHub = ms % 2;
        BootStartUSB();
        runFor(ms);
        if (ms % 3 == 0) {
            controller.reportLength = sizeof(guide);
            memcpy(controller.report, guide, sizeof(guide));
            controller.hasReport = true;
        }
        if (ms % 4 < 2) {
            plug(false);
            runFor(1000);
            CHECK(xpad_num == 0);
        }
        stop();
    }
}

static void testFailure(void) {
    startTest("USB: controller failure");
    newController(true);
    BootStartUSB();
    runFor(1000);
    CHECK(xpad_num == 1);

    controller.isDead = true;
    REGISTER(intrstatus) |= OHCI_INTR_UE;
    USBGetEvents();
    CHECK((REGISTER(intrenable) & OHCI_INTR_MIE) == 0);
    CHECK(usb_hcd.state == USB_HCD_STOPPED);
    CHECK(next_pending_urb() == NULL);
    runFor(1000);
    stop();

    // Works again after a restart
    newController(true);
    BootStartUSB();
    runFor(1000);
    CHECK(xpad_num == 1);
    press(50);
    CHECK(XPAD_current.keys[0] == 50);
    stop();
}

static void testFailedStart(void) {
    int writes;

    startTest("USB: controller that doesn't start");
    newController(true);
    controller.isStuck = true;
    BootStartUSB();
    CHECK(usb_hcd.state == USB_HCD_STOPPED);
    CHECK(allocationCount == 0);
    runFor(1000);
    CHECK(xpad_num == 0);
    writes = controller.writes;
    stop();
    CHECK(controller.writes == writes); // It was stopped already

    newController(true);
    BootStartUSB();
    runFor(1000);
    CHECK(xpad_num == 1);
    stop();
}

static void testFailureWhileWaiting(void) {
    startTest("USB: controller failure while waiting for a device");
    for (int transfers = 1; transfers < 80; transfers++) {
        uint32_t start;

        newController(false);
        if (transfers >= 40) {
            controller.type = GAMEPAD_ONE;
        }
        BootStartUSB();
        plug(true);
        controller.transfersUntilDead = transfers;
        start                         = now;
        while (!controller.isDead && now - start < 3000 * 1000) {
            runFor(1);
        }
        CHECK(controller.isDead);
        CHECK(now - start < 2000 * 1000); // Would be 5 seconds for each try
        runFor(200);
        stop();
    }
}

static void setConfig(const void* config, uint32_t length) {
    controller.config       = config;
    controller.configLength = length;
}

static void testLastEndpoint(void) {
    static const uint8_t config[] = {
        9, USB_DT_CONFIG, 25, 0, 1, 1, 0, 0x80, 50,
        9, USB_DT_INTERFACE, 0, 0, 1, 0x58, 0x42, 0, 0,
        7, USB_DT_ENDPOINT, 0x8F, 3, 32, 0, 4};

    startTest("USB: gamepad that uses the last endpoint");
    newController(true);
    setConfig(config, sizeof(config));
    BootStartUSB();
    runFor(1000);
    CHECK(xpad_num == 1);
    press(70);
    CHECK(XPAD_current.keys[0] == 70);
    plug(false);
    runFor(1000);
    CHECK(xpad_num == 0);
    stop();
}

static void testBadDescriptors(void) {
    // Another descriptor instead of the endpoint
    static const uint8_t noEndpoint[] = {
        9, USB_DT_CONFIG, 36, 0, 1, 1, 0, 0x80, 50,
        9, USB_DT_INTERFACE, 0, 0, 1, 0x58, 0x42, 0, 0,
        18, USB_DT_DEVICE, 0x10, 0x01, 0, 0, 0, 8, 0x5E, 0x04, 0x89, 0x02, 0, 1, 0, 0, 0, 1};
    // It's longer the second time
    static const uint8_t grows[] = {
        9, USB_DT_CONFIG, 0, 0xF0, 1, 1, 0, 0x80, 50,
        9, USB_DT_INTERFACE, 0, 0, 1, 0x58, 0x42, 0, 0,
        7, USB_DT_ENDPOINT, 0x81, 3, 32, 0, 4};
    static const uint8_t tooShort[] = {4, USB_DT_CONFIG, 4, 0, 1, 1, 0, 0x80};

    startTest("USB: bad descriptors");
    for (int i = 0; i < 4; i++) {
        newController(true);
        if (i == 0) {
            setConfig(noEndpoint, sizeof(noEndpoint));
        } else if (i == 1) {
            setConfig(grows, sizeof(grows));
            controller.firstLength = sizeof(grows);
        } else if (i == 2) {
            setConfig(tooShort, sizeof(tooShort));
        } else {
            controller.hasStrings      = true;
            controller.hasShortStrings = true;
        }
        BootStartUSB();
        runFor(3000);
        if (i == 0 || i == 2) {
            CHECK(xpad_num == 0);
        } else {
            CHECK(xpad_num == 1);
        }
        if (i == 3) {
            CHECK(strcmp(usb_hcd.root_hub->children[0]->name, "USB device 045e:0289") == 0);
        }
        stop();
    }
}

static void testReservedEndpoint(void) {
    // Endpoint 0 is only for control transfers. The second one also has a usable endpoint.
    static const uint8_t onlyReserved[] = {
        9, USB_DT_CONFIG, 25, 0, 1, 1, 0, 0x80, 50,
        9, USB_DT_INTERFACE, 0, 0, 1, 0x58, 0x42, 0, 0,
        7, USB_DT_ENDPOINT, 0x80, 3, 32, 0, 4};
    static const uint8_t both[] = {
        9, USB_DT_CONFIG, 32, 0, 1, 1, 0, 0x80, 50,
        9, USB_DT_INTERFACE, 0, 0, 2, 0x58, 0x42, 0, 0,
        7, USB_DT_ENDPOINT, 0x80, 3, 32, 0, 4,
        7, USB_DT_ENDPOINT, 0x81, 3, 32, 0, 4};

    startTest("USB: gamepad with a reserved endpoint");
    newController(true);
    setConfig(onlyReserved, sizeof(onlyReserved));
    BootStartUSB();
    runFor(1000);
    CHECK(xpad_num == 0);
    stop();

    newController(true);
    setConfig(both, sizeof(both));
    BootStartUSB();
    runFor(1000);
    CHECK(xpad_num == 1);
    press(80);
    CHECK(XPAD_current.keys[0] == 80);
    stop();
}

static void testDamagedDescriptors(void) {
    static const uint8_t* const originals[] = {configDescriptor, config360, configOne};
    static const uint8_t        values[]    = {0, 1, 2, 3, 4, 5, 7, 9, 0x21, 0x7F, 0x80, 0xFF};

    startTest("USB: damaged descriptors");
    for (int i = 0; i < 1500; i++) {
        uint8_t  config[200];
        uint32_t length;

        startRandom(i);
        newController(true);
        controller.type = pickRandom(3);
        length          = originals[controller.type][2];
        memcpy(config, originals[controller.type], length);
        for (int left = 1 + pickRandom(5); left > 0; left--) {
            config[pickRandom(length)] = pickRandom(2) == 0 ? pickRandom(256) : values[pickRandom(sizeof(values))];
        }
        if (pickRandom(3) != 0) { // Otherwise it's refused because of its length most of the time
            config[2] = length;
            config[3] = 0;
        }
        setConfig(config, length);
        controller.hasStrings      = pickRandom(2);
        controller.hasShortStrings = pickRandom(2);
        BootStartUSB();
        runFor(400);
        for (int j = 0; j < 3; j++) {
            controller.reportLength = pickRandom(sizeof(controller.report) + 1);
            for (int k = 0; k < sizeof(controller.report); k++) {
                controller.report[k] = pickRandom(256);
            }
            controller.hasReport = true;
            controller.sentCount = 0;
            runFor(20);
        }
        plug(false);
        runFor(200);
        stop();
    }
}

static void testBadHubs(void) {
    // A gamepad that says it's a hub too
    static const uint8_t config[] = {
        9, USB_DT_CONFIG, 41, 0, 2, 1, 0, 0x80, 50,
        9, USB_DT_INTERFACE, 0, 0, 1, 0x58, 0x42, 0, 0,
        7, USB_DT_ENDPOINT, 0x81, 3, 32, 0, 4,
        9, USB_DT_INTERFACE, 1, 0, 1, USB_CLASS_HUB, 0, 0, 0,
        7, USB_DT_ENDPOINT, 0x82, 3, 1, 0, 12};

    startTest("USB: hubs with something wrong");
    newController(true);
    setConfig(config, sizeof(config));
    controller.isAlsoHub = true;
    BootStartUSB();
    runFor(2000);
    CHECK(usb_hcd.root_hub->children[0]->actconfig->interface[0].driver == &xpad_driver);
    CHECK(usb_hcd.root_hub->children[0]->actconfig->interface[1].driver != &hub_driver);
    for (int i = 0; i < 4; i++) {
        press(60 + i);
        CHECK(XPAD_current.keys[0] == 60 + i);
    }
    stop();

    for (uint32_t length = 1; length < 7; length++) {
        newController(true);
        controller.hasHub        = true;
        controller.hubReplyLimit = length;
        BootStartUSB();
        runFor(3000);
        CHECK(xpad_num == 0);
        CHECK(usb_get_intfdata(usb_hcd.root_hub->children[0]->actconfig->interface) == NULL);
        stop();
    }

    // Its interrupt endpoint stalls, so it can't tell about changes anymore
    newController(true);
    controller.hasHub = true;
    BootStartUSB();
    runFor(3000);
    CHECK(xpad_num == 1);
    controller.hubErrors    = 1;
    controller.hubErrorCode = CC_STALL;
    runFor(4000);
    CHECK(xpad_num == 1 && controller.hubResets == 2);
    plugIntoHub(false);
    runFor(1000);
    CHECK(xpad_num == 0);
    stop();
}

static void testUnnamedGamepad(void) {
    startTest("USB: gamepad without a vendor");
    newController(true);
    controller.isUnnamed = true;
    BootStartUSB();
    runFor(1000);
    CHECK(xpad_num == 1);
    stop();
}

static void testNoMemory(void) {
    startTest("USB: not enough memory");
    for (int i = 1; i < 400; i++) {
        newController(true);
        controller.hasHub       = i % 2;
        controller.type         = i % 4 < 2 ? GAMEPAD_ONE : GAMEPAD_ORIGINAL;
        allocationsUntilFailure = i / 4 + 1;
        BootStartUSB();
        runFor(1500);
        plug(false);
        runFor(500);
        CHECK(xpad_num == 0);
        stop();
    }
}

static void testNoBandwidth(void) {
    startTest("USB: no time left for another gamepad");
    newController(false);
    BootStartUSB();
    runFor(100);
    for (int i = 0; i < NUM_INTS; i++) {
        ohci.load[i] += 900;
    }
    plug(true);
    runFor(2000);
    CHECK(xpad_num == 0);
    plug(false);
    runFor(500);
    for (int i = 0; i < NUM_INTS; i++) {
        ohci.load[i] -= 900;
    }
    plug(true);
    runFor(2000);
    CHECK(xpad_num == 1);
    press(80);
    CHECK(XPAD_current.keys[0] == 80);
    stop();
}

static void testFrozen(void) {
    startTest("USB: controller that hangs");
    newController(true);
    BootStartUSB();
    runFor(1000);
    CHECK(xpad_num == 1);
    controller.isFrozen = true;
    plug(false);
    runFor(20000);
    CHECK(usb_hcd.state == USB_HCD_STOPPED);
    CHECK(xpad_num == 0 || next_pending_urb() == NULL);
    stop();
}

static void testGone(void) {
    startTest("USB: controller that disappears");
    for (int i = 0; i < 2; i++) {
        newController(true);
        BootStartUSB();
        runFor(1000);
        CHECK(xpad_num == 1);
        if (i == 1) { // While something is being cancelled
            struct usb_device* const device                                                  = usb_hcd.root_hub->children[0];

            ((struct xpad_info*)usb_get_intfdata(device->actconfig->interface))->urb->status = -ENOENT;
            start_unlink(((struct xpad_info*)usb_get_intfdata(device->actconfig->interface))->urb);
        }
        controller.isGone = true;
        USBGetEvents();
        CHECK(usb_hcd.state == USB_HCD_STOPPED);
        CHECK(list_empty(&usb_hcd.root_hub->children[0]->urb_list));
        CHECK(list_empty(&usb_hcd.root_hub->urb_list));
        BootStopUSB();
        CHECK(allocationCount == 0);
    }
}

static void stall(bool isOut) {
    controller.gamepad.isStalled[isOut] = true;
}

static void testStalledGamepad(void) {
    startTest("USB: gamepad with a stalled endpoint");
    for (int i = 0; i < 4; i++) {
        newController(true);
        controller.hasHub = i % 2;
        controller.type   = i < 2 ? GAMEPAD_ORIGINAL : GAMEPAD_360;
        BootStartUSB();
        runFor(3000);
        CHECK(xpad_num == 1);
        for (int j = 0; j < 5; j++) { // An odd and an even number of packets before it
            const uint8_t data[20] = {0, sizeof(data), 0, i < 2 ? 0 : 0x10, i < 2 ? 0xFF : 0};
            const uint8_t none[20] = {0, sizeof(none)};

            report(data, sizeof(data));
            CHECK(XPAD_current.keys[0] == 0xFF);
            if (j % 2) {
                report(data, sizeof(data));
            }
            report(none, sizeof(none));
            CHECK(XPAD_current.keys[0] == 0);
            stall(false);
            runFor(300);
            CHECK(controller.clearCount == j + 1);
        }
        CHECK(controller.hubResets == i % 2);
        press(40);
        stop();
    }

    // It refuses at first
    newController(true);
    BootStartUSB();
    runFor(1000);
    controller.clearErrors = 2;
    stall(false);
    runFor(500);
    CHECK(controller.clearErrors == 0 && controller.clearCount == 1);
    press(30);
    CHECK(XPAD_current.keys[0] == 30);

    // It never works. That may not take all the time, or break unplugging it.
    controller.clearErrors = 1000;
    stall(false);
    runFor(3000);
    CHECK(controller.clearErrors == 997);
    controller.clearErrors = 0;
    plug(false);
    runFor(1000);
    CHECK(xpad_num == 0);
    controller.gamepad.isStalled[0] = false;
    plug(true);
    runFor(1000);
    press(20);
    CHECK(XPAD_current.keys[0] == 20);
    stop();

    // It stalls again each time
    newController(true);
    BootStartUSB();
    runFor(1000);
    for (int i = 0; i < 3000; i++) {
        stall(false);
        runFor(1);
    }
    CHECK(xpad_num == 1 && controller.clearCount > 10 && controller.clearCount <= 31);
    runFor(200);
    press(10);
    CHECK(XPAD_current.keys[0] == 10);
    stop();

    // It goes away, or everything stops, at any time before or while it's cleared
    for (int i = 0; i < 130; i++) {
        newController(true);
        controller.hasHub = i % 2;
        BootStartUSB();
        runFor(1500);
        CHECK(xpad_num == 1);
        stall(false);
        runFor(i);
        if (i % 3 == 0) {
            plug(false);
            runFor(500);
            CHECK(xpad_num == 0);
        } else if (i % 3 == 1) {
            controller.isDead = true;
            REGISTER(intrstatus) |= OHCI_INTR_UE;
            runFor(500);
        }
        stop();
    }
}

static void testStalledOutput(void) {
    const uint8_t guide[] = {0x07, 0x30, 9, 2, 1, 0x5B};

    startTest("USB: Xbox One gamepad with a stalled output");
    newController(true);
    controller.type = GAMEPAD_ONE;
    BootStartUSB();
    runFor(1000);
    CHECK(xpad_num == 1 && controller.isPoweredOn);
    for (int i = 0; i < 3; i++) {
        controller.sentCount = 0;
        stall(true);
        report(guide, sizeof(guide)); // The answer to this one is lost
        runFor(300);
        CHECK(controller.sentCount == 0);
        report(guide, sizeof(guide));
        runFor(300);
        CHECK(controller.sentCount == 1 && controller.sent[0][0] == 0x01 && controller.clearCount == i + 1);
        controller.sentCount = 0;
        report(guide, sizeof(guide));
        CHECK(controller.sentCount == 1);
    }

    // Both at once
    stall(true);
    report(guide, sizeof(guide));
    stall(false);
    runFor(500);
    controller.sentCount = 0;
    report(guide, sizeof(guide));
    runFor(300);
    CHECK(controller.sentCount == 1);
    stop();
}

static void testStalledKeyboard(void) {
    static const uint8_t config[] = {
        9, USB_DT_CONFIG, 34, 0, 1, 1, 0, 0xA0, 50,
        9, USB_DT_INTERFACE, 0, 0, 1, 3, 1, 1, 0,
        9, 0x21, 0x10, 0x01, 0, 1, 0x22, 63, 0,
        7, USB_DT_ENDPOINT, 0x81, 3, 8, 0, 10};
    const uint8_t key[8]  = {0, 0, 0x04};
    const uint8_t none[8] = {0};

    startTest("USB: keyboard with a stalled endpoint");
    newController(true);
    controller.product = 0x046DC31C;
    setConfig(config, sizeof(config));
    BootStartUSB();
    runFor(1000);
    CHECK(xpad_num == 0);
    for (int i = 0; i < 4; i++) {
        report(key, sizeof(key));
        CHECK(UsbKeyBoardGetCharacter() == 'a');
        report(none, sizeof(none));
        stall(false);
        runFor(300);
        CHECK(controller.clearCount == i + 1);
    }
    plug(false);
    runFor(1000);
    stop();
}

static void pressRemote(uint16_t key, bool isHeld) {
    const uint8_t data[6] = {0, 6, key >> 8, key, isHeld ? 0x40 : 0x60, 0};

    report(data, sizeof(data));
}

static void testRemoteButtons(void) {
    static const struct {
        uint16_t key;
        int      button, state; // -1 if there's none
    } keys[] = {
        {RC_KEY_SELECT,     TRIGGER_XPAD_KEY_A,               -1},
        {  RC_KEY_BACK,     TRIGGER_XPAD_KEY_B,  XPAD_STATE_BACK},
        {  RC_KEY_INFO,     TRIGGER_XPAD_KEY_X,               -1},
        {  RC_KEY_PLAY,                     -1, XPAD_STATE_START},
        {    RC_KEY_UP,    TRIGGER_XPAD_PAD_UP,               -1},
        {  RC_KEY_DOWN,  TRIGGER_XPAD_PAD_DOWN,               -1},
        {  RC_KEY_LEFT,  TRIGGER_XPAD_PAD_LEFT,               -1},
        { RC_KEY_RIGHT, TRIGGER_XPAD_PAD_RIGHT,               -1},
        {  RC_KEY_STOP,                     -1,               -1},
    };

    startTest("USB: DVD remote keys used as buttons");
    newController(true);
    controller.product = 0x045E0284;
    BootStartUSB();
    runFor(1000);
    for (int i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
        for (int button = TRIGGER_XPAD_KEY_A; button <= TRIGGER_XPAD_PAD_RIGHT; button++) {
            pressRemote(keys[i].key, false);
            CHECK(isButtonPressed(button) == (button == keys[i].button));
            CHECK(button != keys[i].button || isButtonPressed(button) == 0); // Only once
            pressRemote(keys[i].key, true);
            CHECK(isButtonPressed(button) == 0);
        }
        for (int state = XPAD_STATE_START; state <= XPAD_STATE_BACK; state++) {
            pressRemote(keys[i].key, false);
            CHECK(isStatePressed(state) == (state == keys[i].state));
            CHECK(state != keys[i].state || isStatePressed(state) == 0);
            pressRemote(keys[i].key, true);
            CHECK(isStatePressed(state) == 0);
        }
        pressRemote(keys[i].key, false);
        CHECK(isAcceptPressed() == (keys[i].button == TRIGGER_XPAD_KEY_A || keys[i].state == XPAD_STATE_START));
        CHECK(isAcceptPressed() == false);
        pressRemote(keys[i].key, false);
        CHECK(isCancelPressed() == (keys[i].button == TRIGGER_XPAD_KEY_B || keys[i].state == XPAD_STATE_BACK));
        CHECK(isCancelPressed() == false);
    }

    // Pressed where nothing uses it, it doesn't confirm a dialog that's shown later.
    pressRemote(RC_KEY_PLAY, false);
    runFor(400);
    CHECK(isStatePressed(XPAD_STATE_START) == 1);
    pressRemote(RC_KEY_PLAY, false);
    runFor(600);
    CHECK(isStatePressed(XPAD_STATE_START) == 0);
    plug(false);
    runFor(1000);
    stop();
}

static void testLeftStick(void) {
    startTest("USB: left stick used as buttons");
    newController(false);
    memset(&XPAD_current, 0, sizeof(XPAD_current));
    forgetPressedButtons();
    stopButtonRepeat();
    for (int button = TRIGGER_XPAD_STICK_UP; button <= TRIGGER_XPAD_STICK_DOWN; button++) {
        const int sign            = button == TRIGGER_XPAD_STICK_UP ? 1 : -1;

        XPAD_current.stick_left_y = sign * 10000; // Not enough
        CHECK(isButtonPressedOrRepeated(TRIGGER_XPAD_STICK_UP) == 0 && isButtonPressedOrRepeated(TRIGGER_XPAD_STICK_DOWN) == 0);
        XPAD_current.stick_left_y = sign * 32767;
        CHECK(isButtonPressedOrRepeated(TRIGGER_XPAD_STICK_UP) == (sign == 1) && isButtonPressedOrRepeated(TRIGGER_XPAD_STICK_DOWN) == (sign == -1));
        CHECK(isButtonRepeated() == false);
        CHECK(isButtonPressedOrRepeated(button) == 0);
        now += 500 * 1000;
        CHECK(isButtonPressedOrRepeated(button) == 1 && isButtonPressedOrRepeated(button) == 0);
        CHECK(isButtonRepeated());
        XPAD_current.stick_left_y = 0;
        now += 500 * 1000;
        CHECK(isButtonPressedOrRepeated(button) == 0);
    }
    CHECK(isButtonPressed(TRIGGER_XPAD_PAD_UP) == 0 && isButtonPressed(TRIGGER_XPAD_PAD_DOWN) == 0);

    // Page Up and Page Down go to the first one that's checked
    pending_key      = 0x4B;
    pending_key_time = getMS();
    CHECK(isButtonPressed(TRIGGER_XPAD_STICK_DOWN) == 0 && isButtonPressed(TRIGGER_XPAD_STICK_UP) == 1);
    CHECK(isButtonPressed(TRIGGER_XPAD_TRIGGER_RIGHT) == 0);
    pending_key      = 0x4E;
    pending_key_time = getMS();
    CHECK(isButtonPressed(TRIGGER_XPAD_TRIGGER_LEFT) == 1 && isButtonPressed(TRIGGER_XPAD_STICK_DOWN) == 0);

    // Home and End
    pending_key      = 0x4A;
    pending_key_time = getMS();
    CHECK(isButtonPressed(TRIGGER_XPAD_END) == 0 && isButtonPressed(TRIGGER_XPAD_HOME) == 1 && isButtonPressed(TRIGGER_XPAD_HOME) == 0);
    pending_key      = 0x4D;
    pending_key_time = getMS();
    CHECK(isButtonPressed(TRIGGER_XPAD_HOME) == 0 && isButtonPressed(TRIGGER_XPAD_END) == 1);
}

// ---- Screen saver ----

static uint32_t shownPicture; // Its address

static void     writeGPU(uint32_t offset, uint32_t value) {
    CHECK(offset == 0x600800);
    shownPicture = value;
}

static int getRandom(void) {
    static uint32_t state;

    state = state * 1103515245 + 12345;
    return state >> 1;
}

static bool isScreenSaver(void) {
    CHECK(shownPicture == FB_START || shownPicture == SCREEN_SAVER_START);
    CHECK(isScreenSaverShown() == (shownPicture == SCREEN_SAVER_START));
    return isScreenSaverShown();
}

// Like the menus, in ms
static void waitInMenu(uint32_t ms) {
    for (uint32_t i = 0; i < ms; i += 50) {
        now += 50 * 1000;
        updateScreenSaver();
    }
}

// Nothing is pressed, and nothing was for a while
static void startScreenSaver(bool mustShow) {
    memset(&XPAD_current, 0, sizeof(XPAD_current));
    forgetPressedButtons();
    xblastSettings.OSsettings.screenSaver = 1;
    now                                   = 1000 * 1000; // It's in microseconds, and would start again from 0 in the middle of a test
    last_used_time                        = 0;
    remoteKeyTime                         = 0;
    pending_key                           = 0;
    current_remote_key                    = 0;
    updateScreenSaver();
    keepScreenOn();
    if (mustShow) {
        waitInMenu(5 * 60 * 1000);
        CHECK(isScreenSaver());
    }
}

static void pressKeyboard(uint8_t modifiers, uint8_t key) {
    static struct usb_kbd_info keyboard;

    memset(&keyboard, 0, sizeof(keyboard));
    keyboard.buffer[0] = modifiers;
    keyboard.buffer[2] = key;
    usb_kbd_process_report(&keyboard, 8);
}

static bool isAnyButtonUsed(void) {
    bool isUsed = UsbKeyBoardGetCharacter() != 0;

    for (int button = TRIGGER_XPAD_KEY_A; button <= TRIGGER_XPAD_END; button++) {
        isUsed = isButtonPressedOrRepeated(button) || isUsed;
    }
    return isStatePressed(XPAD_STATE_START) || isStatePressed(XPAD_STATE_BACK) || isUsed;
}

static void testScreenSaverTime(void) {
    startTest("Screen saver: 5 minutes without input");
    shownPicture = FB_START;
    startScreenSaver(false);
    waitInMenu(5 * 60 * 1000 - 50);
    CHECK(isScreenSaver() == false);
    waitInMenu(50);
    CHECK(isScreenSaver());
    waitInMenu(20 * 60 * 1000);
    CHECK(isScreenSaver());
    keepScreenOn();
    CHECK(isScreenSaver() == false);

    // Work with a progress bar
    startScreenSaver(false);
    for (int i = 0; i < 20; i++) {
        waitInMenu(60 * 1000);
        keepScreenOn();
        CHECK(isScreenSaver() == false);
    }

    // Work that doesn't call runBackgroundTasks(). The result is shown for 5 minutes.
    startScreenSaver(false);
    waitInMenu(4 * 60 * 1000);
    now += 10 * 60 * 1000 * 1000;
    waitInMenu(5 * 60 * 1000);
    CHECK(isScreenSaver() == false);
    waitInMenu(50);
    CHECK(isScreenSaver());

    // Turned off, then on again
    startScreenSaver(false);
    xblastSettings.OSsettings.screenSaver = 0;
    waitInMenu(20 * 60 * 1000);
    CHECK(isScreenSaver() == false);
    xblastSettings.OSsettings.screenSaver = 1;
    waitInMenu(5 * 60 * 1000 - 50);
    CHECK(isScreenSaver() == false);
    waitInMenu(50);
    CHECK(isScreenSaver());

    // The time starts again at 0 when XBlast OS is restarted
    BootStopUSB();
    CHECK(isScreenSaver() == false);
    now = 0;
    waitInMenu(4 * 60 * 1000);
    CHECK(isScreenSaver() == false);
}

static void testScreenSaverController(void) {
    static const struct xpad_data inputs[] = {
        {.keys = {0xFF}},
        {.keys = {0, 0x31}},
        {.keys = {0, 0, 0, 0, 0, 0xFF}},
        {.pad = XPAD_PAD_UP},
        {.pad = XPAD_PAD_RIGHT},
        {.state = XPAD_STATE_START},
        {.state = XPAD_STATE_BACK},
        {.state = XPAD_STATE_LEFT},
        {.trig_left = 0xFF},
        {.trig_right = 0xFF},
        {.stick_left_y = 32767},
        {.stick_left_y = -32768},
        {.stick_left_x = -32768},
        {.stick_right_x = 32767},
        {.stick_right_y = -32768},
    };
    static const struct xpad_data small = {.stick_left_x = 8000, .stick_right_y = -8000, .trig_left = 20, .keys = {3}};
    static const struct xpad_data none;

    startTest("Screen saver: the controller only ends it");
    for (int i = 0; i < sizeof(inputs) / sizeof(inputs[0]); i++) {
        const bool isButton = inputs[i].state != XPAD_STATE_LEFT && inputs[i].stick_left_x == 0 && inputs[i].stick_right_x == 0 && inputs[i].stick_right_y == 0;

        startScreenSaver(true);
        XPAD_current = inputs[i];
        CHECK(isAnyButtonUsed() == false && isScreenSaver()); // Received after the last update
        waitInMenu(50);
        CHECK(isScreenSaver() == false);
        for (int j = 0; j < 20; j++) { // Still held
            CHECK(isAnyButtonUsed() == false);
            waitInMenu(50);
        }
        XPAD_current = none;
        CHECK(isAnyButtonUsed() == false);
        XPAD_current = inputs[i];
        CHECK(isAnyButtonUsed() == isButton);
    }

    // Any use keeps it on
    startScreenSaver(false);
    for (int i = 0; i < 5; i++) {
        waitInMenu(4 * 60 * 1000);
        XPAD_current.pad = XPAD_PAD_DOWN;
        waitInMenu(50);
        XPAD_current.pad = 0;
        CHECK(isScreenSaver() == false);
    }

    // Sticks and triggers that aren't quite in the middle
    startScreenSaver(false);
    XPAD_current = small;
    waitInMenu(5 * 60 * 1000);
    CHECK(isScreenSaver());
    XPAD_current = none;
}

static void testScreenSaverKeys(void) {
    startTest("Screen saver: the keyboard and the DVD remote only end it");
    for (int key = 0; key <= 0x63; key++) {
        if (key > 0 && key < 4) {
            continue; // Not a key
        }
        startScreenSaver(true);
        pressKeyboard(key == 0 ? 0x02 : 0, key); // Shift for 0
        CHECK(isAnyButtonUsed() == false && isScreenSaver());
        waitInMenu(50);
        CHECK(isScreenSaver() == false && isAnyButtonUsed() == false);
    }
    pressKeyboard(0, 0x28); // Enter again
    CHECK(isAPressed());
    pressKeyboard(0, 0);

    startScreenSaver(true);
    current_remote_key = RC_KEY_SELECT;
    remotekeyIsRepeat  = false;
    remoteKeyTime      = getMS();
    CHECK(isAnyButtonUsed() == false && isScreenSaver());
    waitInMenu(50);
    CHECK(isScreenSaver() == false && isAnyButtonUsed() == false);
    current_remote_key = RC_KEY_SELECT;
    remoteKeyTime      = getMS();
    CHECK(isAPressed());
}

// How many pixels aren't black
static uint32_t countStarPixels(void) {
    uint32_t count = 0;

    for (uint32_t i = 0; i < vmode.width * vmode.height; i++) {
        count += starPicture[i] != 0xFF000000;
    }
    return count;
}

static void testStars(void) {
    static const VideoMode modes[] = {
        { 640, 480},
        { 720, 576},
        {1280, 720},
        { 640, 480}
    };
    static uint32_t before[FB_SIZE / 4];
    const uint32_t  oldWidth = vmode.width, oldHeight = vmode.height;

    startTest("Screen saver: stars");
    startScreenSaver(false);
    waitInMenu(5 * 60 * 1000);
    for (int i = 0; i < sizeof(modes) / sizeof(modes[0]); i++) {
        // Another cable: initVideo() does this in an interrupt
        vmode.width  = modes[i].width;
        vmode.height = modes[i].height;
        shownPicture = FB_START;
        memset(&starPicture[vmode.width * vmode.height], 0x55, sizeof(starPicture) - vmode.width * vmode.height * 4);
        for (int j = 0; j < 1000; j++) {
            waitInMenu(50);
            if (j % 100 != 0) {
                continue;
            }
            CHECK(isScreenSaver());
            CHECK(countStarPixels() > STAR_COUNT && countStarPixels() <= STAR_COUNT * 9); // The old ones are erased
        }
        for (uint32_t j = vmode.width * vmode.height; j < FB_SIZE / 4; j++) {
            if (starPicture[j] != 0x55555555) {
                CHECK(false);
                break;
            }
        }
    }

    // They move, but not more often than needed
    memcpy(before, starPicture, sizeof(before));
    now += 10 * 1000;
    updateScreenSaver();
    CHECK(memcmp(before, starPicture, sizeof(before)) == 0);
    now += 10 * 1000;
    updateScreenSaver();
    CHECK(memcmp(before, starPicture, sizeof(before)) != 0);

    keepScreenOn();
    CHECK(isScreenSaver() == false);
    vmode.width  = oldWidth;
    vmode.height = oldHeight;
}

static void testScreenSaver(void) {
    const uint32_t start = now;

    newController(false);
    testScreenSaverTime();
    testScreenSaverController();
    testScreenSaverKeys();
    testStars();
    startScreenSaver(false);
    now = start;
}

static void testStalledRemote(void) {
    startTest("USB: DVD remote with a stalled endpoint");
    newController(true);
    controller.product = 0x045E0284;
    BootStartUSB();
    runFor(1000);
    CHECK(xpad_num == 0);
    for (int i = 0; i < 4; i++) {
        const uint8_t data[6] = {0, 6, 0xEA, 0x0A + i, 0x40, 0};

        report(data, sizeof(data));
        CHECK(current_remote_key == 0xEA0A + i);
        stall(false);
        runFor(300);
        CHECK(controller.clearCount == i + 1);
    }
    plug(false);
    runFor(1000);
    stop();
}

static void testMuteDevice(void) {
    uint32_t start;

    startTest("USB: device that doesn't answer");
    newController(false);
    BootStartUSB();
    controller.isMute = true;
    plug(true);
    runFor(200);
    CHECK(xpad_num == 0);
    stop();

    // Already there when the console is switched on
    newController(true);
    controller.isMute = true;
    start             = now;
    BootStartUSB();
    CHECK(now - start < 4000 * 1000);
    runFor(30000);
    CHECK(xpad_num == 0);
    controller.isMute = false;
    plug(false);
    runFor(1000);
    plug(true);
    runFor(1000);
    CHECK(xpad_num == 1);
    press(50);
    CHECK(XPAD_current.keys[0] == 50);
    stop();

    // It's replaced while it's still being waited for
    newController(false);
    BootStartUSB();
    controller.isMute = true;
    plug(true);
    runFor(3000);
    plug(false);
    controller.isMute = false;
    runFor(3000);
    plug(true);
    runFor(3000);
    CHECK(xpad_num == 1);
    stop();
}

static void testStopWhileStarting(void) {
    startTest("USB: stop while a device is being set up");
    for (int i = 0; i < 300; i++) {
        newController(false);
        controller.hasHub = i % 2;
        controller.isMute = i % 16 == 3;
        BootStartUSB();
        plug(true);
        runFor(i * 2);
        stop();
    }
}

// The main loop doesn't always run regularly, and can use another device in the meantime
static void testBusyMainLoop(void) {
    startTest("USB: busy main loop while a device is being set up");
    for (int i = 0; i < 40; i++) {
        newController(false);
        BootStartUSB();
        plug(true);
        runFor(i * 5);
        wait_ms_blocking(7000);
        runFor(1000);
        CHECK(xpad_num == 1);
        stop();
    }
    // Slow devices, and something else is reported before the answer
    for (int i = 0; i < 60; i++) {
        newController(true);
        controller.hasHub = true;
        BootStartUSB();
        plugIntoHub(false);
        runFor(500);
        CHECK(xpad_num == 0);
        controller.slowness = 6;
        plugIntoHub(true);
        runFor(20 + i * 7);
        controller.hubPorts[0] |= USB_PORT_STAT_C_OVERCURRENT << 16;
        wait_ms_blocking(7000);
        runFor(3000);
        CHECK(xpad_num == 1);
        stop();
    }
    for (int i = 0; i < 40; i++) {
        struct usb_device* hub;
        uint32_t           count = 0;

        newController(true);
        controller.hasHub = true;
        BootStartUSB();
        plugIntoHub(false);
        runFor(500);
        CHECK(xpad_num == 0);
        hub = usb_hcd.root_hub->children[0];
        plugIntoHub(true);
        for (int j = 0; j < 100; j++) {
            uint8_t status[4], mask;

            runFor(1 + i % 7);
            if (USBLock(&mask)) {
                count += usb_control_msg(hub, usb_rcvctrlpipe(hub, 0), USB_REQ_GET_STATUS, USB_DIR_IN | USB_RT_HUB, 0, 0, status, 4, 1000) == 4;
                USBUnlock(mask);
            }
        }
        CHECK(count == 100);
        runFor(500);
        CHECK(xpad_num == 1);
        press(60);
        CHECK(XPAD_current.keys[0] == 60);
        stop();
    }
}

static void testOutputFirst(void) {
    static const uint8_t config[] = {
        9, USB_DT_CONFIG, 32, 0, 1, 1, 0, 0x80, 50,
        9, USB_DT_INTERFACE, 0, 0, 2, 0x58, 0x42, 0, 0,
        7, USB_DT_ENDPOINT, 0x02, 3, 32, 0, 4,
        7, USB_DT_ENDPOINT, 0x81, 3, 32, 0, 4};
    const uint8_t data[6] = {0, 6, 0xEA, 0x55, 0x40, 0};

    startTest("USB: the first endpoint is an output");
    newController(true);
    setConfig(config, sizeof(config));
    BootStartUSB();
    runFor(1000);
    CHECK(xpad_num == 1);
    CHECK(usb_pipeendpoint(((struct xpad_info*)usb_get_intfdata(usb_hcd.root_hub->children[0]->actconfig->interface))->urb->pipe) == 1);
    press(45);
    CHECK(XPAD_current.keys[0] == 45);
    stop();

    newController(true);
    controller.product = 0x045E0284;
    setConfig(config, sizeof(config));
    BootStartUSB();
    runFor(1000);
    CHECK(usb_pipeendpoint(((struct xremote_info*)usb_get_intfdata(usb_hcd.root_hub->children[0]->actconfig->interface))->urb->pipe) == 1);
    report(data, sizeof(data));
    CHECK(current_remote_key == 0xEA55);
    stop();
}

static void countCompletion(struct urb* urb) {
    (*(int*)urb->context)++;
}

// The way USB drives are used
static void testBulk(void) {
    static const uint8_t config[] = {
        9, USB_DT_CONFIG, 32, 0, 1, 1, 0, 0x80, 50,
        9, USB_DT_INTERFACE, 0, 0, 2, 0xFF, 0, 0, 0,
        7, USB_DT_ENDPOINT, BULK_ENDPOINT, USB_ENDPOINT_XFER_BULK, 64, 0, 0,
        7, USB_DT_ENDPOINT, USB_DIR_IN | BULK_ENDPOINT, USB_ENDPOINT_XFER_BULK, 64, 0, 0};
    static const int       lengths[] = {1, 64, 512, 4095, 4096, 4097, 8192, 10000, 16384};
    static uint8_t         data[BULK_SIZE], copy[BULK_SIZE];
    struct usb_ctrlrequest setup = {USB_DIR_IN, USB_REQ_GET_DESCRIPTOR, USB_DT_DEVICE << 8, 0, sizeof(deviceDescriptor)};
    struct usb_device*     device;
    struct urb *           bulk, *request;
    uint32_t               in, out;
    int                    length, bulkCount = 0, requestCount = 0;
    uint8_t                mask;

    startTest("USB: bulk transfers");
    newController(true);
    setConfig(config, sizeof(config));
    BootStartUSB();
    runFor(1000);
    device = usb_hcd.root_hub->children[0];
    CHECK(device != NULL && device->state == USB_STATE_CONFIGURED && USBLock(&mask));
    in  = usb_rcvbulkpipe(device, BULK_ENDPOINT);
    out = usb_sndbulkpipe(device, BULK_ENDPOINT);
    for (int i = 0; i < BULK_SIZE; i++) {
        data[i] = i * 7 + i / 256;
    }

    for (int i = 0; i < sizeof(lengths) / sizeof(lengths[0]); i++) {
        controller.bulkLength = controller.bulkPosition = 0;
        CHECK(usb_bulk_msg(device, out, data, lengths[i], &length, 1000) == 0 && length == lengths[i]);
        memset(copy, 0, sizeof(copy));
        CHECK(usb_bulk_msg(device, in, copy, lengths[i], &length, 1000) == 0 && length == lengths[i]);
        CHECK(memcmp(copy, data, lengths[i]) == 0 && copy[lengths[i]] == 0);
    }

    // Less than what was asked for, also if that ends one of the first parts
    for (int i = 0; i < 9000; i += 100) {
        controller.bulkLength   = i;
        controller.bulkPosition = 0;
        CHECK(usb_bulk_msg(device, in, copy, 10000, &length, 1000) == 0 && length == i);
    }
    CHECK(usb_bulk_msg(device, out, data, 0, &length, 1000) == 0 && length == 0);

    // Doesn't answer, but works again afterwards
    for (int i = 0; i < 20; i++) {
        controller.isBulkWaiting = true;
        CHECK(usb_bulk_msg(device, i % 2 ? in : out, copy, 10000, &length, 5 + i) == -ETIMEDOUT);
        controller.isBulkWaiting = false;
        controller.bulkLength = controller.bulkPosition = 0;
        CHECK(usb_bulk_msg(device, out, data, 5000, &length, 1000) == 0 && length == 5000);
        CHECK(usb_bulk_msg(device, in, copy, 5000, &length, 1000) == 0 && length == 5000 && memcmp(copy, data, 5000) == 0);
    }

    // One is cancelled while the other list is in use too
    bulk    = usb_alloc_urb();
    request = usb_alloc_urb();
    for (int i = 0; i < 10; i++) {
        controller.isBulkWaiting = true;
        controller.slowness      = 10;
        usb_fill_bulk_urb(bulk, device, in, copy, 5000, countCompletion, &bulkCount);
        usb_fill_control_urb(request, device, usb_rcvctrlpipe(device, 0), (void*)&setup, data + 10000, sizeof(deviceDescriptor), countCompletion, &requestCount);
        CHECK(usb_submit_urb(bulk) == 0 && usb_submit_urb(request) == 0);
        usb_wait(i, NULL);
        CHECK(usb_unlink_urb(bulk) == 0 && bulk->status == -ENOENT && bulkCount == i + 1 && requestCount == i);
        usb_wait(100, NULL);
        CHECK(requestCount == i + 1 && request->status == 0 && request->actual_length == sizeof(deviceDescriptor));
        CHECK(memcmp(data + 10000, deviceDescriptor, sizeof(deviceDescriptor)) == 0);
    }
    usb_free_urb(bulk);
    usb_free_urb(request);
    controller.isBulkWaiting = false;
    controller.slowness      = 0;

    // Stalls
    for (int isOut = 0; isOut < 2; isOut++) {
        const uint32_t pipe                 = isOut ? out : in;

        controller.gamepad.isStalled[isOut] = true;
        CHECK(usb_bulk_msg(device, pipe, copy, 10000, &length, 1000) == -EPIPE && length == 0);
        CHECK(usb_bulk_msg(device, pipe, copy, 10, &length, 1000) == -EPIPE);
        CHECK(usb_clear_halt(device, pipe) == 0);
        controller.bulkLength   = isOut ? 0 : 5000;
        controller.bulkPosition = 0;
        CHECK(usb_bulk_msg(device, pipe, copy, 5000, &length, 1000) == 0 && length == 5000);
    }
    USBUnlock(mask);
    stop();
}

void testUsb(void) {
    testStart();
    testName();
    testPlug();
    testHub();
    testHubReset();
    test360();
    testOne();
    testFailure();
    testFailedStart();
    testFailureWhileWaiting();
    testLastEndpoint();
    testBadDescriptors();
    testReservedEndpoint();
    testDamagedDescriptors();
    testBadHubs();
    testUnnamedGamepad();
    testNoMemory();
    testNoBandwidth();
    testFrozen();
    testGone();
    testStalledGamepad();
    testStalledOutput();
    testStalledKeyboard();
    testRemoteButtons();
    testLeftStick();
    testScreenSaver();
    testStalledRemote();
    testMuteDevice();
    testStopWhileStarting();
    testBusyMainLoop();
    testOutputFirst();
    testBulk();
}
