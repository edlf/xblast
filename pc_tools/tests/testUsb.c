#include "drivers/usb/core/hcd.h"
#include "linux/usb.h"
#include "tests.h"

static unsigned int readRegister(unsigned int address);
static void         writeRegister(unsigned int value, unsigned int address);
static void        *allocate(unsigned int size, unsigned int alignment);
static void         release(void *memory);

// All the USB code except for most drivers, that talks to the controller below. The makefile hides everything defined
// here from the other tests.
#undef readl
#undef writel
#define readl(address)            readRegister((unsigned int)(address))
#define writel(value, address)    writeRegister(value, (unsigned int)(address))
#define malloc(size)              allocate(size, 256)
#define free(memory)              release(memory)
#define dma_address(memory)       ((uint32_t)(memory))
#define IoInputByte(port)         0
#define IoOutputByte(port, value) ((void)(value))
#include "drivers/usb/core/buffer_simple.c"
#include "drivers/usb/core/config.c"
#include "drivers/usb/core/hcd.c"
#include "drivers/usb/core/hub.c"
#include "drivers/usb/core/message.c"
#include "drivers/usb/core/urb.c"
#include "drivers/usb/core/usb-debug.c"
#include "drivers/usb/core/usb.c"
#include "drivers/usb/host/ohci-hcd.c"
#include "drivers/usb/sys/BootUSB.c"
#include "drivers/usb/sys/xpad.c"
#undef malloc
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
#define CC_UNDERRUN        9

typedef struct {
    unsigned char address, newAddress;
    unsigned char setup[8];
    unsigned int  replyPosition;
} Device;

static struct {
    unsigned int  registers[sizeof(struct ohci_regs) / 4];
    unsigned int  resetTime, portResetTime, powerTime;
    unsigned int  powerWait;       // From power to the first use of the root hub
    unsigned int  operationalWait; // From reset to operational
    unsigned int  doneList;
    bool          isDead;
    int           transfersUntilDead; // 0 = never

    // A gamepad on the first port, or on the last port of a hub that is
    bool          isMute; // Never answers
    bool          hasHub;
    bool          hasStrings; // Of the gamepad
    Device        hub, gamepad;
    unsigned int  hubPorts[HUB_PORT_COUNT]; // Status, and the changes in the upper half
    bool          hasReport;
    unsigned char report[20];
} controller;

static unsigned int        now; // In microseconds
static int                 allocationCount;

static const unsigned char deviceDescriptor[] = {18, USB_DT_DEVICE, 0x10, 0x01, 0, 0, 0, 8, 0x5E, 0x04, 0x89, 0x02, 0, 1, 0, 0, 0, 1};
static const unsigned char configDescriptor[] = {
    9, USB_DT_CONFIG, 25, 0, 1, 1, 0, 0x80, 50,
    9, USB_DT_INTERFACE, 0, 0, 1, 0x58, 0x42, 0, 0,
    7, USB_DT_ENDPOINT, 0x81, 3, 32, 0, 4};

// Same with a maker and a product. Some devices fill their strings with spaces.
static const unsigned char namedDeviceDescriptor[] = {18, USB_DT_DEVICE, 0x10, 0x01, 0, 0, 0, 8, 0x5E, 0x04, 0x89, 0x02, 0, 1, 1, 2, 0, 1};
static const unsigned char strings[][20]           = {
    {4, USB_DT_STRING, 0x09, 0x04},
    {14, USB_DT_STRING, 'A', 0, 'C', 0, 'M', 0, 'E', 0, ' ', 0, ' ', 0},
    {14, USB_DT_STRING, 'P', 0, 'a', 0, 'd', 0, ' ', 0, 0x42, 0x04, ' ', 0},
};

static const unsigned char hubDeviceDescriptor[] = {18, USB_DT_DEVICE, 0x10, 0x01, USB_CLASS_HUB, 0, 0, 8, 0x5E, 0x04, 0x88, 0x02, 0, 1, 0, 0, 0, 1};
static const unsigned char hubConfigDescriptor[] = {
    9, USB_DT_CONFIG, 25, 0, 1, 1, 0, 0x80, 50,
    9, USB_DT_INTERFACE, 0, 0, 1, USB_CLASS_HUB, 0, 0, 0,
    7, USB_DT_ENDPOINT, 0x81, 3, 1, 0, 12};
static const unsigned char hubDescriptor[] = {9, USB_DT_HUB, HUB_PORT_COUNT, 0, 0, 10, 0, 0, 0xFF};

// Used by the start and stop code

void                       XRemoteInit(void) {}
void                       UsbKeyBoardInit(void) {}
void                       UsbStorageInit(void) {}

unsigned int               getMS(void) {
    return now / 1000;
}

unsigned int getElapsedTimeSince(unsigned int start) {
    return getMS() - start;
}

// Aligned like the ones of the firmware
static void *allocate(unsigned int size, unsigned int alignment) {
    unsigned char *const memory = malloc(size + alignment + sizeof(void *));
    void **const         result = (void **)(((unsigned int)memory + sizeof(void *) + alignment - 1) & ~(alignment - 1));

    result[-1]                  = memory;
    allocationCount++;
    return result;
}

static void release(void *memory) {
    if (memory != NULL) {
        allocationCount--;
        free(((void **)memory)[-1]);
    }
}

static const unsigned char *getReply(const Device *device, unsigned int *length) {
    static const unsigned char noStatus[4];
    const unsigned char *const setup = device->setup;
    const bool                 isHub = device == &controller.hub;

    *length                          = 0;
    if (setup[0] == USB_DIR_IN && setup[1] == USB_REQ_GET_DESCRIPTOR) {
        if (setup[3] == USB_DT_DEVICE) {
            *length = sizeof(deviceDescriptor);
            return isHub ? hubDeviceDescriptor : controller.hasStrings ? namedDeviceDescriptor
                                                                       : deviceDescriptor;
        }
        if (setup[3] == USB_DT_STRING && !isHub && controller.hasStrings) {
            CHECK(setup[2] < 3);
            *length = strings[setup[2]][0];
            return strings[setup[2]];
        }
        if (setup[3] == USB_DT_CONFIG) {
            *length = sizeof(configDescriptor);
            return isHub ? hubConfigDescriptor : configDescriptor;
        }
    }
    if (isHub && setup[1] == USB_REQ_GET_DESCRIPTOR && setup[3] == USB_DT_HUB) {
        *length = sizeof(hubDescriptor);
        return hubDescriptor;
    }
    if (isHub && setup[1] == USB_REQ_GET_STATUS) {
        *length = setup[6];
        if (setup[0] == (USB_DIR_IN | USB_RT_PORT)) {
            CHECK(setup[4] >= 1 && setup[4] <= HUB_PORT_COUNT);
            return (const unsigned char *)&controller.hubPorts[setup[4] - 1];
        }
        return noStatus;
    }
    return NULL;
}

// Requests without data are carried out by their status stage
static void finishRequest(Device *device) {
    const unsigned char *const setup = device->setup;
    unsigned int              *port;

    device->address = device->newAddress;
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

static Device *findDevice(unsigned int address) {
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
static const unsigned char *getEvent(const Device *device, unsigned int *length) {
    static unsigned char changes;

    if (device == &controller.gamepad) {
        if (!controller.hasReport) {
            return NULL;
        }
        controller.hasReport = false;
        *length              = sizeof(controller.report);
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

// Returns the condition code, or -1 if there's no answer yet
static int transfer(struct ed *ed, struct td *td) {
    const unsigned int   endpoint = ed->hwINFO >> 7 & 0xF;
    const unsigned int   length   = td->hwCBP == 0 ? 0 : td->hwBE - td->hwCBP + 1;
    Device *const        device   = findDevice(ed->hwINFO & 0x7F);
    const unsigned char *reply;
    unsigned int         replyLength;

    if (controller.isMute) {
        return -1;
    }
    if (device == NULL) {
        return CC_NOT_RESPONDING;
    }

    if (endpoint != 0) {
        reply = getEvent(device, &replyLength);
        if (reply == NULL) {
            return -1;
        }
        device->replyPosition = 0;
    } else if ((td->hwINFO & TD_DP) == TD_DP_SETUP) {
        CHECK(length == 8);
        memcpy(device->setup, (void *)td->hwCBP, 8);
        device->replyPosition = 0;
        if (device->setup[1] == USB_REQ_SET_ADDRESS) {
            device->newAddress = device->setup[2];
        }
        td->hwCBP = 0;
        return TD_CC_NOERROR;
    } else {
        if (length == 0) {
            finishRequest(device);
            return TD_CC_NOERROR;
        }
        reply = getReply(device, &replyLength);
    }

    replyLength -= device->replyPosition;
    if (replyLength >= length) {
        memcpy((void *)td->hwCBP, &reply[device->replyPosition], length);
        device->replyPosition += length;
        td->hwCBP = 0;
        return TD_CC_NOERROR;
    }
    memcpy((void *)td->hwCBP, &reply[device->replyPosition], replyLength);
    device->replyPosition += replyLength;
    td->hwCBP += replyLength;
    return td->hwINFO & TD_R ? TD_CC_NOERROR : CC_UNDERRUN;
}

static void runList(unsigned int first) {
    for (struct ed *ed = (struct ed *)first; ed != NULL; ed = (struct ed *)ed->hwNextED) {
        while ((ed->hwINFO & ED_SKIP) == 0 && (ed->hwHeadP & ED_H) == 0 && (ed->hwHeadP & ~0xF) != ed->hwTailP) {
            struct td *const td = (struct td *)(ed->hwHeadP & ~0xF);
            int              code;

            if (controller.transfersUntilDead != 0 && --controller.transfersUntilDead == 0) {
                controller.isDead = true;
                REGISTER(intrstatus) |= OHCI_INTR_UE;
                return;
            }
            code = transfer(ed, td);
            if (code < 0) {
                break;
            }
            td->hwINFO          = (td->hwINFO & 0x0FFFFFFF) | code << 28;
            ed->hwHeadP         = td->hwNextTD | (code != 0 ? ED_H : 0);
            td->hwNextTD        = controller.doneList;
            controller.doneList = (unsigned int)td;
        }
    }
}

static void runFrame(void) {
    struct ohci_hcca *const hcca    = (struct ohci_hcca *)REGISTER(hcca);
    const unsigned int      control = REGISTER(control);

    if (controller.isDead || hcca == NULL || (control & OHCI_CTRL_HCFS) != OHCI_USB_OPER) {
        return;
    }
    hcca->frame_no++;
    REGISTER(intrstatus) |= OHCI_INTR_SF;
    if (control & OHCI_CTRL_PLE) {
        runList(hcca->int_table[hcca->frame_no % NUM_INTS]);
    }
    if ((control & OHCI_CTRL_CLE) && !controller.isDead) {
        runList(REGISTER(ed_controlhead));
    }
    if (controller.doneList != 0 && hcca->done_head == 0) {
        hcca->done_head     = controller.doneList;
        controller.doneList = 0;
        REGISTER(intrstatus) |= OHCI_INTR_WDH;
    }
}

void wait_us_blocking(unsigned int us) {
    const unsigned int frame = now / 1000;

    now += us;
    if (now / 1000 != frame) {
        runFrame();
    }
}

void wait_ms_blocking(unsigned int ms) {
    while (ms-- > 0) {
        wait_us_blocking(1000);
    }
}

static void plugIntoHub(bool isPlugged) {
    controller.hubPorts[HUB_PORT] = RH_PS_PPS | USB_PORT_STAT_C_CONNECTION << 16 | (isPlugged ? USB_PORT_STAT_CONNECTION : 0);
}

static unsigned int readRegister(unsigned int address) {
    const unsigned int offset = address - REGISTERS_ADDRESS;

    CHECK(offset < sizeof(controller.registers));
    if (offset == offsetof(struct ohci_regs, cmdstatus) && now - controller.resetTime >= RESET_TIME_US) {
        REGISTER(cmdstatus) &= ~OHCI_HCR;
    }
    if (offset == offsetof(struct ohci_regs, intrdisable)) {
        return REGISTER(intrenable);
    }
    if (offset == offsetof(struct ohci_regs, roothub.b) && controller.powerWait == 0) {
        controller.powerWait = now - controller.powerTime; // The root hub is being set up
    }
    if (offset == offsetof(struct ohci_regs, roothub.portstatus[0])) {
        unsigned int *const port = &REGISTER(roothub.portstatus[0]);

        if ((*port & RH_PS_PRS) && now - controller.portResetTime >= PORT_RESET_TIME_US) {
            *port = (*port & ~RH_PS_PRS) | RH_PS_PES | RH_PS_PRSC;
            if (controller.hasHub) {
                controller.hub.address = controller.hub.newAddress = 0;
                memset(controller.hubPorts, 0, sizeof(controller.hubPorts));
                plugIntoHub(true);
            } else {
                controller.gamepad.address = controller.gamepad.newAddress = 0;
            }
        }
    }
    return controller.registers[offset / 4];
}

static void writeRegister(unsigned int value, unsigned int address) {
    const unsigned int offset = address - REGISTERS_ADDRESS;
    const unsigned int ports  = offsetof(struct ohci_regs, roothub.portstatus[0]);

    CHECK(offset < sizeof(controller.registers));
    if (offset >= ports) {
        unsigned int *const port = &controller.registers[offset / 4];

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

    switch (offset) {
    case offsetof(struct ohci_regs, cmdstatus):
        if (value & OHCI_HCR) {
            REGISTER(control)    = OHCI_USB_SUSPEND;
            REGISTER(intrenable) = 0;
            REGISTER(intrstatus) = 0;
            REGISTER(hcca)       = 0;
            controller.resetTime = now;
            controller.doneList  = 0;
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
    REGISTER(roothub.a) = POWER_DELAY_MS / 2 << 24 | PORT_COUNT;
    allocationCount     = 0;
    if (isPlugged) {
        plug(true);
    }
}

// What the main loop and the interrupt do
static void runFor(unsigned int ms) {
    while (ms-- > 0) {
        wait_ms_blocking(1);
        USBGetEvents();
        USBPoll();
    }
}

static void press(unsigned char pressure) {
    memset(controller.report, 0, sizeof(controller.report));
    controller.report[1] = sizeof(controller.report);
    controller.report[4] = pressure;
    controller.hasReport = true;
    runFor(50);
}

static void stop(void) {
    const unsigned int start = now;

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
        CHECK(strcmp(running_hcd->self.root_hub->children[0]->name, i == 1 ? "Pad ? (ACME)" : "USB device 045e:0289") == 0);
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
    CHECK(running_hcd->state == USB_STATE_HALT);
    CHECK(next_pending_urb(running_hcd) == NULL);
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

static void testFailureWhileWaiting(void) {
    startTest("USB: controller failure while waiting for a device");
    for (int transfers = 1; transfers < 40; transfers++) {
        unsigned int start;

        newController(false);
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

static void testMuteDevice(void) {
    startTest("USB: device that doesn't answer");
    newController(false);
    BootStartUSB();
    controller.isMute = true;
    plug(true);
    runFor(200);
    CHECK(xpad_num == 0);
    stop();
}

void testUsb(void) {
    testStart();
    testName();
    testPlug();
    testHub();
    testFailure();
    testFailureWhileWaiting();
    testMuteDevice();
}
