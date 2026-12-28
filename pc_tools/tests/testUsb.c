#include "drivers/usb/usb_wrapper.h"
#include "tests.h"

static unsigned int readRegister(unsigned int address);
static void         writeRegister(unsigned int value, unsigned int address);
static void        *allocate(unsigned int size, unsigned int alignment);
static void         release(void *memory);

// All the USB code except for most drivers, that talks to the controller below. The makefile hides everything defined
// here from the other tests.
#undef readl
#undef writel
#undef kmalloc
#undef kfree
#undef pci_free_consistent
#define readl(address)                                    readRegister((unsigned int)(address))
#define writel(value, address)                            writeRegister(value, (unsigned int)(address))
#define kmalloc(size, flags)                              allocate(size, 32)
#define kfree(memory)                                     release(memory)
#define dma_address(memory)                               ((dma_addr_t)(memory))
#define pci_alloc_consistent(device, size, handle)        ((void *)(*(handle) = (dma_addr_t)allocate(size, 256)))
#define pci_free_consistent(device, size, memory, handle) release(memory)
#define IoInputByte(port)                                 0
#define IoOutputByte(port, value)                         ((void)(value))
#include "drivers/usb/core/buffer_simple.c"
#include "drivers/usb/core/config.c"
#include "drivers/usb/core/hcd-pci.c"
#include "drivers/usb/core/hcd.c"
#include "drivers/usb/core/hub.c"
#include "drivers/usb/core/message.c"
#include "drivers/usb/core/urb.c"
#include "drivers/usb/core/usb-debug.c"
#include "drivers/usb/core/usb.c"
#include "drivers/usb/host/ohci-hcd.c"
#include "drivers/usb/sys/BootUSB.c"
#include "drivers/usb/sys/linuxwrapper.c"
#include "drivers/usb/sys/usbwrapper.c"
#include "drivers/usb/sys/xpad.c"

#define REGISTERS_ADDRESS  0xFED00000
#define REGISTER(name)     controller.registers[offsetof(struct ohci_regs, name) / 4]
#define PORT_COUNT         4
#define POWER_DELAY_MS     50
#define RESET_TIME_US      10
#define PORT_RESET_TIME_US 10000
#define PORT_CHANGES       0x001F0000
#define CC_NOT_RESPONDING  5
#define CC_UNDERRUN        9

static struct {
    unsigned int  registers[sizeof(struct ohci_regs) / 4];
    unsigned int  resetTime, portResetTime, powerTime;
    unsigned int  powerWait;       // From power to the first use of the root hub
    unsigned int  operationalWait; // From reset to operational
    unsigned int  doneList;
    bool          isDead;
    int           transfersUntilDead; // 0 = never

    // A gamepad on the first port
    bool          isMute; // Never answers
    unsigned char address, newAddress;
    unsigned char setup[8];
    unsigned int  replyPosition;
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

// Used by the start and stop code

void         XRemoteInit(void) {}
void         XRemoteRemove(void) {}
void         UsbKeyBoardInit(void) {}
void         UsbKeyBoardRemove(void) {}
void         UsbStorageInit(void) {}
void         UsbStorageRemove(void) {}

unsigned int getMS(void) {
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

static const unsigned char *getReply(unsigned int *length) {
    const unsigned char *const setup = controller.setup;

    *length                          = 0;
    if (setup[0] == USB_DIR_IN && setup[1] == USB_REQ_GET_DESCRIPTOR) {
        if (setup[3] == USB_DT_DEVICE) {
            *length = sizeof(deviceDescriptor);
            return deviceDescriptor;
        }
        if (setup[3] == USB_DT_CONFIG) {
            *length = sizeof(configDescriptor);
            return configDescriptor;
        }
    }
    return NULL;
}

// Returns the condition code, or -1 if there's no answer yet
static int transfer(struct ed *ed, struct td *td) {
    const unsigned int   address  = ed->hwINFO & 0x7F;
    const unsigned int   endpoint = ed->hwINFO >> 7 & 0xF;
    const unsigned int   length   = td->hwCBP == 0 ? 0 : td->hwBE - td->hwCBP + 1;
    const unsigned char *reply;
    unsigned int         replyLength;

    if (controller.isMute) {
        return -1;
    }
    if ((REGISTER(roothub.portstatus[0]) & RH_PS_PES) == 0 || address != controller.address) {
        return CC_NOT_RESPONDING;
    }

    if (endpoint != 0) {
        if (!controller.hasReport) {
            return -1;
        }
        controller.hasReport     = false;
        controller.replyPosition = 0;
        reply                    = controller.report;
        replyLength              = sizeof(controller.report);
    } else if ((td->hwINFO & TD_DP) == TD_DP_SETUP) {
        CHECK(length == 8);
        memcpy(controller.setup, (void *)td->hwCBP, 8);
        controller.replyPosition = 0;
        if (controller.setup[1] == USB_REQ_SET_ADDRESS) {
            controller.newAddress = controller.setup[2];
        }
        td->hwCBP = 0;
        return TD_CC_NOERROR;
    } else {
        if (length == 0) {
            controller.address = controller.newAddress; // After the status stage
            return TD_CC_NOERROR;
        }
        reply = getReply(&replyLength);
    }

    replyLength -= controller.replyPosition;
    if (replyLength >= length) {
        memcpy((void *)td->hwCBP, &reply[controller.replyPosition], length);
        controller.replyPosition += length;
        td->hwCBP = 0;
        return TD_CC_NOERROR;
    }
    memcpy((void *)td->hwCBP, &reply[controller.replyPosition], replyLength);
    controller.replyPosition += replyLength;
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
            *port              = (*port & ~RH_PS_PRS) | RH_PS_PES | RH_PS_PRSC;
            controller.address = controller.newAddress = 0;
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
    CHECK(XPAD_current[0].keys[0] == 200);
    press(0);
    CHECK(XPAD_current[0].keys[0] == 0);
    stop();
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
        CHECK(XPAD_current[0].keys[0] == 100);
        plug(false);
        runFor(2000);
        CHECK(xpad_num == 0);
        CHECK(XPAD_current[0].keys[0] == 0);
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
    CHECK(((struct usb_hcd *)xx_ohci_dev.data)->state == USB_STATE_HALT);
    CHECK(next_pending_urb(xx_ohci_dev.data) == NULL);
    runFor(1000);
    stop();

    // Works again after a restart
    newController(true);
    BootStartUSB();
    runFor(1000);
    CHECK(xpad_num == 1);
    press(50);
    CHECK(XPAD_current[0].keys[0] == 50);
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
    testPlug();
    testFailure();
    testFailureWhileWaiting();
    testMuteDevice();
}
