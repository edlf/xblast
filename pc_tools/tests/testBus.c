// SPDX-License-Identifier: GPL-2.0-or-later

#include "BootIde.h"
#include "BootVideo.h"
#include "boot.h"
#include "i2c.h"
#include "ioports.h"
#include "string.h"
#include "tests.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/PowerManagement.h"

static uint8_t  inputByte(uint16_t port);
static uint16_t inputWord(uint16_t port);
static uint32_t inputDword(uint16_t port);
static void     outputByte(uint16_t port, uint8_t value);
static void     outputWord(uint16_t port, uint16_t value);
static void     outputDword(uint16_t port, uint32_t value);

// The I2C and PCI code, that talks to the hardware below. The makefile hides everything defined here from the other
// tests.
#define IoInputByte              inputByte
#define IoInputWord              inputWord
#define IoInputDword             inputDword
#define IoOutputByte             outputByte
#define IoOutputWord             outputWord
#define IoOutputDword            outputDword
#define getMotherboardRevision() revision
#define canPowerDown()           (isFlashing == false)
#define showStoppingDrive(title) (isMessageShown = isDriveStopped == false)
#define BootIdeStandby()         (isDriveStopped = true)
static XboxMotherboardRevision revision;
static bool                    isFlashing, isDriveStopped, isMessageShown;

// What the interrupts use
#include "cpu.h"
#include "drivers/usb/sys/BootUSB.h"
#include "lib/time/timeManagement.h"
#include "memory_layout.h"
static uint16_t idt[256][4]; // Instead of the table of the CPU
static bool     areInterruptsOn;
static int      usbEventCount;
#undef IDT_LOC
#define IDT_LOC       idt
#define disableAPIC() (areInterruptsOn = true)
#define USBGetEvents  countUsbEvents

static void countUsbEvents(void) {
    usbEventCount++;
}

#include "drivers/pci/BootInterrupts.c"
#include "drivers/pci/i2cio.c"
#include "drivers/pci/pci.c"

#define GIVE_UP_MS 5000 // A stuck bus works again after this, so that waiting without a limit fails the test

uint32_t xbox_ram;

static struct {
    uint32_t ticks;
    uint32_t startTicks;
    bool     isBusy;     // Other traffic that never ends
    bool     isStuck;    // Transfers never end
    int      errorsLeft; // Transfers that fail, -1 = all of them
    uint16_t status;
    uint8_t  address, reg, count;
    uint8_t  data[4];
    int      position; // In data
    int      transferCount;
    uint32_t registers[256]; // Of any device
    uint8_t  lastWrite[4];
    uint8_t  missingAddress; // No device answers there
    char     smcVersion[4];
    int      versionPosition; // In smcVersion
    void*    powerOff[5];     // Where to continue when the SMC cuts the power, because the firmware waits for that forever

    uint32_t pciAddress;
    uint8_t  pciConfig[256];

    uint8_t  pic[2][8]; // What was written to each interrupt controller, commands and data
    int      picCount[2];
    uint8_t  waitingIRQs; // A bit for each one of the slave that has to wait
    int      ideStatusReads;
    uint16_t word8000, word8020;
} bus;

static void start(void) {
    memset(&bus, 0, sizeof(bus));
    revision       = XboxMotherboardRevision_1_1;
    bus.ticks      = 0xFFFFFFFF - TIMER_TICKS_PER_MS; // Starts again from 0 during the test
    bus.startTicks = bus.ticks;
}

static uint32_t elapsedMS(void) {
    return (bus.ticks - bus.startTicks) / TIMER_TICKS_PER_MS;
}

static bool hasGivenUp(void) {
    return elapsedMS() >= GIVE_UP_MS;
}

static void transfer(uint8_t command) {
    const bool isRead = bus.address & 1;

    CHECK(bus.waitingIRQs & 1 << (IRQ_SMC - 8)); // It would use the bus in the middle of this transfer
    bus.transferCount++;
    bus.position = 0;
    if (bus.isStuck && hasGivenUp() == false) {
        return;
    }
    if (bus.errorsLeft != 0 || (bus.missingAddress != 0 && bus.address >> 1 == bus.missingAddress)) {
        bus.errorsLeft -= bus.errorsLeft > 0;
        bus.status |= I2C_STATUS_ERROR;
        return;
    }
    if (isRead) {
        memcpy(bus.data, &bus.registers[bus.reg], 4);
        bus.count = 4;
    } else {
        memcpy(bus.lastWrite, bus.data, 4);
    }
    if (bus.address == SMC_ADDRESS << 1 && bus.reg == SMC_REG_RESPONSE && bus.data[0] == SMC_RESPONSE_POWER_OFF_READY) {
        __builtin_longjmp(bus.powerOff, 1);
    }
    if (isRead == false && bus.address == SMC_ADDRESS << 1 && bus.reg == SMC_REG_POWER) {
        bus.registers[SMC_REG_POWER] = bus.data[0];
        __builtin_longjmp(bus.powerOff, 1);
    }
    if (bus.smcVersion[0] != '\0' && bus.address >> 1 == SMC_ADDRESS && bus.reg == SMC_REG_VERSION) {
        if (isRead) {
            bus.data[0] = bus.smcVersion[bus.versionPosition++ % 3];
        } else {
            bus.versionPosition = bus.data[0];
        }
    }
    bus.status |= I2C_STATUS_DONE;
}

static uint8_t* pciData(uint16_t port) {
    return &bus.pciConfig[(bus.pciAddress & 0xfc) + port - 0xcfc];
}

static uint8_t inputByte(uint16_t port) {
    bus.ticks += 4;
    if (port >= 0xcfc && port <= 0xcff) {
        return *pciData(port);
    }
    switch (port) {
    case I2C_STATUS:
        if (bus.isStuck && hasGivenUp()) {
            bus.status |= I2C_STATUS_DONE;
        }
        return bus.status;
    case I2C_DATA:
        return (bus.position == 0 && bus.count == 4 && bus.reg >= 0xC0) ? 4 : bus.data[0];
    case I2C_BLOCK_DATA:
        return bus.data[bus.position++ & 3];
    case 0x1f7:
        bus.ideStatusReads++;
        break;
    case 0xa1:
        return bus.waitingIRQs;
    }
    return 0;
}

static uint16_t inputWord(uint16_t port) {
    bus.ticks += 4;
    if (port == I2C_STATUS) {
        return bus.status | ((bus.isBusy && hasGivenUp() == false) ? I2C_STATUS_BUS_BUSY : 0);
    }
    if (port == 0x8000 || port == 0x8020) {
        return port == 0x8000 ? bus.word8000 : bus.word8020;
    }
    if (port == I2C_DATA) {
        return bus.data[0] | bus.data[1] << 8;
    }
    return 0;
}

static uint32_t inputDword(uint16_t port) {
    bus.ticks += 4;
    if (port == 0xcfc) {
        return *(uint32_t*)pciData(port);
    }
    return (port == TIMER_PORT) ? bus.ticks : 0;
}

static void outputByte(uint16_t port, uint8_t value) {
    bus.ticks += 4;
    if (port >= 0xcfc && port <= 0xcff) {
        *pciData(port) = value;
    }
    switch (port) {
    case I2C_CONTROL:
        transfer(value);
        break;
    case I2C_ADDRESS:
        bus.address  = value;
        bus.position = 0;
        break;
    case I2C_REGISTER:
        bus.reg = value;
        break;
    case I2C_BLOCK_DATA:
        bus.data[bus.position++ & 3] = value;
        break;
    case 0xa1:
        bus.waitingIRQs = value;
        // Fall through
    case 0x20:
    case 0x21:
    case 0xa0:
        bus.pic[port >> 7][bus.picCount[port >> 7]++ & 7] = value;
        break;
    }
}

static void outputWord(uint16_t port, uint16_t value) {
    bus.ticks += 4;
    if (port == I2C_STATUS) {
        bus.status &= ~value;
    } else if (port == 0x8000) {
        bus.word8000 &= ~value;
    } else if (port == 0x8020) {
        bus.word8020 = value;
    } else if (port == I2C_DATA && bus.position == 0) {
        bus.data[0] = value;
        bus.data[1] = value >> 8;
    }
}

static void outputDword(uint16_t port, uint32_t value) {
    if (port == 0xcf8) {
        bus.pciAddress = value;
    } else if (port == 0xcfc) {
        *(uint32_t*)pciData(port) = value;
    }
}

void wait_us_blocking(uint32_t us) {
    bus.ticks += us * TIMER_TICKS_PER_MS / 1000;
}

static void testTransfers(void) {
    uint32_t value = 0;

    startTest("I2C: reads and writes");
    start();
    bus.registers[0x20] = 0x89ABCDEF;
    CHECK(i2cRead(0x10, 0x20, 1, &value) == ERR_SUCCESS && value == 0xEF);
    CHECK(i2cRead(0x10, 0x20, 2, &value) == ERR_SUCCESS && value == 0xCDEF);
    CHECK(i2cRead(0x10, 0x20, 4, &value) == ERR_SUCCESS && value == 0x89ABCDEF);
    CHECK(i2cReadByte(0x10, 0x20) == 0xEF);
    CHECK(i2cWrite(0x10, 0x20, 4, 0x12345678) == ERR_SUCCESS && memcmp(bus.lastWrite, "\x78\x56\x34\x12", 4) == 0);
    CHECK(i2cWrite(0x10, 0x20, 1, 0x55) == ERR_SUCCESS && bus.lastWrite[0] == 0x55);

    bus.errorsLeft = 3; // Tries again
    CHECK(i2cRead(0x10, 0x20, 1, &value) == ERR_SUCCESS && value == 0xEF);
    bus.errorsLeft = -1;
    CHECK(i2cRead(0x10, 0x20, 1, &value) == ERR_I2C_ERROR_BUS);
    CHECK(i2cWrite(0x10, 0x20, 1, 0) == ERR_I2C_ERROR_BUS);
    CHECK(i2cReadByte(0x10, 0x20) == ERR_I2C_ERROR_BUS);
}

static void testStuck(void) {
    uint32_t value;

    startTest("I2C: stuck bus");
    for (int i = 0; i < 2; i++) {
        start();
        bus.isBusy  = i == 0;
        bus.isStuck = i == 1;
        CHECK(i2cRead(0x10, 0x20, 1, &value) == ERR_I2C_ERROR_TIMEOUT);
        CHECK(elapsedMS() >= 35 && elapsedMS() < 100);
        CHECK(i2cWrite(0x10, 0x20, 1, 0) == ERR_I2C_ERROR_TIMEOUT);
        CHECK(i2cReadByte(0x10, 0x20) == ERR_I2C_ERROR_BUS); // The callers only know this one
        CHECK(elapsedMS() < 300);
        CHECK(bus.transferCount == (bus.isStuck ? 3 : 0));

        bus.isBusy = bus.isStuck = false;
        CHECK(i2cRead(0x10, 0x20, 1, &value) == ERR_SUCCESS);
    }
}

static void testTemperatures(void) {
    int temperature;

    startTest("I2C: temperatures");
    start();
    bus.registers[0x01] = 45;
    bus.registers[0x0A] = 40;
    CHECK(getCPUTemperature(&temperature) && temperature == 45);
    CHECK(getBoardTemperature(&temperature) && temperature == 40);

    revision            = XboxMotherboardRevision_1_6;
    bus.registers[0xC1] = 0xFFFF3780; // 55.5 degrees
    CHECK(getCPUTemperature(&temperature) && temperature == 55);
    CHECK(getBoardTemperature(&temperature) && temperature == 40);

    for (int i = 0; i < 4; i++) {
        start();
        revision       = (i & 1) ? XboxMotherboardRevision_1_6 : XboxMotherboardRevision_1_1;
        bus.isStuck    = i & 2;
        bus.errorsLeft = -1;
        CHECK(getCPUTemperature(&temperature) == false);
        CHECK(getBoardTemperature(&temperature) == false);
        CHECK(elapsedMS() < 300);
    }
}

// What was written to a register of the SMC, or -1 if the last transfer wasn't that
static int writtenToSMC(uint8_t smcRegister) {
    return bus.address == SMC_ADDRESS << 1 && bus.reg == smcRegister ? bus.lastWrite[0] : -1;
}

static uint8_t revisionOf(const char* smcVersion, bool hasFocus) {
    start();
    strcpy(bus.smcVersion, smcVersion);
    bus.versionPosition = 1; // Someone has read a part of it
    bus.missingAddress  = hasFocus ? 0 : FOCUS_ADDRESS;
    return detectMotherboardRevision();
}

static void testMotherboardRevision(void) {
    startTest("I2C: motherboard revision");
    CHECK(revisionOf("01D", false) == XboxMotherboardRevision_DEVKIT);
    CHECK(revisionOf("DBG", false) == XboxMotherboardRevision_DEBUGKIT);
    CHECK(revisionOf("P01", false) == XboxMotherboardRevision_1_0);
    CHECK(revisionOf("P05", false) == XboxMotherboardRevision_1_1);
    CHECK(revisionOf("P11", false) == XboxMotherboardRevision_1_2);
    CHECK(revisionOf("P11", true) == XboxMotherboardRevision_1_4);
    CHECK(revisionOf("P2L", false) == XboxMotherboardRevision_1_6);
    CHECK(revisionOf("XYZ", false) == XboxMotherboardRevision_UNKNOWN);

    start();
    bus.errorsLeft = -1;
    CHECK(detectMotherboardRevision() == XboxMotherboardRevision_UNKNOWN);
}

static void testSMC(void) {
    uint8_t value = 0;

    startTest("I2C: system management controller");
    start();
    bus.registers[0x04] = 0x06;
    CHECK(smcRead(SMC_REG_AV_PACK) == 0x06);
    CHECK(smcTryRead(SMC_REG_AV_PACK, &value) && value == 0x06);
    bus.errorsLeft = -1;
    CHECK(smcTryRead(SMC_REG_AV_PACK, &value) == false && value == 0x06);
    bus.errorsLeft = 0;
    smcWrite(SMC_REG_TRAY, SMC_TRAY_CLOSE);
    CHECK(writtenToSMC(0x0C) == 1);
    smcWrite(SMC_REG_TRAY, SMC_TRAY_EJECT);
    CHECK(writtenToSMC(0x0C) == 0);

    // The other bits of the scratch register stay as they are
    bus.registers[0x1B] = 0x0B;
    smcSkipBootAnimation(true);
    CHECK(writtenToSMC(0x1B) == 0x0F);
    smcSkipBootAnimation(false);
    CHECK(writtenToSMC(0x1B) == 0x0B);
    bus.registers[0x1B] = 0x0F;
    smcSkipBootAnimation(false);
    CHECK(writtenToSMC(0x1B) == 0x0B);

    // Neither do they with safe mode, and it isn't lost when the animation is chosen after it
    smcSetSafeMode(true);
    CHECK(writtenToSMC(0x1B) == 0x2F);
    bus.registers[0x1B] = 0x2F;
    smcSkipBootAnimation(false);
    CHECK(writtenToSMC(0x1B) == 0x2B);
    smcSetSafeMode(false);
    CHECK(writtenToSMC(0x1B) == 0x0F);
}

// Returns true if the power goes off
static bool runMainLoop(void) {
    if (__builtin_setjmp(bus.powerOff)) {
        return true;
    }
    smcPowerOffIfRequested();
    return false;
}

static void testPowerButton(void) {
    startTest("I2C: power button");
    start();
    isPowerButtonPressed = false;
    isDriveStopped       = false;
    isFlashing           = true;
    CHECK(runMainLoop() == false);

    bus.registers[SMC_REG_INTERRUPT_REASON] = 0x01;
    handleInterrupt(IRQ_SMC);
    CHECK(writtenToSMC(0x0D) == 2);
    CHECK(bus.transferCount == 2);  // Nothing else is written
    CHECK(isDriveStopped == false); // Not from the interrupt

    CHECK(runMainLoop() == false);
    CHECK(isDriveStopped == false);
    isFlashing     = false;
    bus.errorsLeft = 60; // More than the retries of a single write
    CHECK(runMainLoop());
    CHECK(isDriveStopped && isMessageShown);
}

static bool isPowerCutBy(void (*function)(void), uint8_t value) {
    isDriveStopped = false;
    if (__builtin_setjmp(bus.powerOff)) {
        return bus.registers[SMC_REG_POWER] == value;
    }
    function();
    return false;
}

static void testReboot(void) {
    startTest("I2C: reboot and power off");
    start();
    isFlashing = true;
    CHECK(isPowerCutBy(smcRebootSlow, SMC_POWER_CYCLE) == false && isDriveStopped == false);
    isFlashing = false;
    CHECK(isPowerCutBy(smcRebootSlow, SMC_POWER_CYCLE) && isDriveStopped); // Before the SMC gets the command
    CHECK(isPowerCutBy(smcRebootQuick, SMC_POWER_RESET) && isDriveStopped == false);
    CHECK(isPowerCutBy(smcPowerOff, SMC_POWER_OFF) && isDriveStopped);
}

static TRAY_STATE getTrayAfter(uint8_t events) {
    trayState                               = TRAY_NO_EVENT;
    bus.registers[SMC_REG_INTERRUPT_REASON] = events;
    handleInterrupt(IRQ_SMC);
    return trayState;
}

static void testTrayEvents(void) {
    startTest("I2C: tray events");
    start();
    isPowerButtonPressed                    = false;
    bus.registers[SMC_REG_INTERRUPT_REASON] = 0x04; // It opens
    handleInterrupt(IRQ_SMC);
    CHECK(writtenToSMC(0x0D) == 4);
    CHECK(trayState == TRAY_OPEN_OR_OPENING);

    bus.registers[SMC_REG_INTERRUPT_REASON] = 0x20; // Its button
    handleInterrupt(IRQ_SMC);
    CHECK(writtenToSMC(0x0C) == 0);
    CHECK(isPowerButtonPressed == false);

    CHECK(getTrayAfter(0x00) == TRAY_NO_EVENT && getTrayAfter(0x02) == TRAY_CLOSED && getTrayAfter(0x40) == TRAY_CLOSING);
    CHECK(getTrayAfter(0x42) == TRAY_CLOSING && getTrayAfter(0x06) == TRAY_OPEN_OR_OPENING); // The last one counts
    CHECK(getTrayAfter(0x60) == TRAY_OPEN_OR_OPENING);                                       // The button opens it again
    avPack = 6;
    getTrayAfter(0x10);
    CHECK(avPack == 0xff);
    avPack                         = 6;
    bus.registers[SMC_REG_AV_PACK] = 6;
    getTrayAfter(0x08); // The same cable
    CHECK(avPack == 6);
    bus.errorsLeft = -1;
    CHECK(getTrayAfter(0x02) == TRAY_NO_EVENT);
}

// transfer() checks that the SMC has to wait during one
static void testBusLock(void) {
    uint32_t value;

    startTest("I2C: the interrupt of the SMC waits during a transfer");
    start();
    bus.waitingIRQs = 0xaf; // As an XBE
    CHECK(i2cWrite(EEPROM_ADDRESS, 1, 1, 5) == ERR_SUCCESS && bus.waitingIRQs == 0xaf);
    CHECK(i2cRead(EEPROM_ADDRESS, 1, 1, &value) == ERR_SUCCESS && bus.waitingIRQs == 0xaf);
    bus.errorsLeft = -1;
    CHECK(i2cRead(EEPROM_ADDRESS, 1, 1, &value) != ERR_SUCCESS && bus.waitingIRQs == 0xaf);
    bus.isBusy = true;
    CHECK(i2cWrite(EEPROM_ADDRESS, 1, 1, 5) == ERR_I2C_ERROR_TIMEOUT && bus.waitingIRQs == 0xaf);
}

static uint32_t getVector(int vector) {
    CHECK(idt[vector][1] == 0x10 && idt[vector][2] == 0x8e00);
    return idt[vector][0] | (uint32_t)idt[vector][3] << 16;
}

static void testInterruptTable(void) {
    startTest("Interrupts: the table of the CPU, and the interrupt controllers");
    start();
    trayState = TRAY_CLOSED;
    msCount   = 5;
    BootInterruptsWriteIdt();
    CHECK(areInterruptsOn && trayState == TRAY_NO_EVENT && msCount == 0);
    for (int i = 0; i < 256; i++) {
        uint32_t expected = (uint32_t)ignoredInterruptStub;

        if (i < 20) {
            expected = (uint32_t)exceptionStubs[i];
        } else if (i >= 0x20 && i < 0x28) {
            expected = (uint32_t)interruptStubs[i - 0x20];
        } else if (i >= 0x70 && i < 0x78) {
            expected = (uint32_t)interruptStubs[i - 0x70 + 8];
        }
        CHECK(getVector(i) == expected);
    }
    CHECK(bus.picCount[0] == 5 && memcmp(bus.pic[0], "\x15\x20\x04\x01\x00", 5) == 0);
    CHECK(bus.picCount[1] == 5 && memcmp(bus.pic[1], isXBE() ? "\x15\x70\x02\x01\xaf" : "\x15\x70\x02\x01\x00", 5) == 0);
}

static void testInterrupts(void) {
    startTest("Interrupts: each one is handled and ended");
    for (int i = 0; i < 2 * 16; i++) {
        const int irq = i % 16;

        if (irq == IRQ_VSYNC) {
            continue; // Writes to the GPU
        }
        start();
        isHardwareReady = i >= 16;
        usbEventCount   = 0;
        msCount         = 0;
        bus.word8000    = 0x0105;
        bus.word8020    = 0x0010;
        handleInterrupt(irq);

        CHECK(msCount == (irq == IRQ_TIMER));
        CHECK(usbEventCount == (isHardwareReady && (irq == 1 || irq == 9)) && bus.ideStatusReads == (isHardwareReady && irq == 14));
        CHECK(bus.word8000 == (irq == 12 ? 0 : 0x0105) && bus.word8020 == (irq == 12 ? 0x0210 : 0x0010) && bus.transferCount == (irq == 12));
        CHECK(bus.picCount[0] == 1 && bus.pic[0][0] == (irq < 8 ? 0x20 : 0x62));
        if (irq == IRQ_SMC) { // Its I2C transfer makes it wait and lets it through again, only then the interrupt is ended
            CHECK(bus.picCount[1] == 3 && memcmp(bus.pic[1], "\x10\x00\x64", 3) == 0);
        } else {
            CHECK(bus.picCount[1] == (irq >= 8) && (irq < 8 || bus.pic[1][0] == 0x60 + irq - 8));
        }
    }
}

static void testPci(void) {
    startTest("PCI: registers");
    start();
    for (int i = 0; i < sizeof(bus.pciConfig); i++) {
        bus.pciConfig[i] = i;
    }
    CHECK(PciReadDword(BUS_1, DEV_IDE, 0x84) == 0x87868584 && bus.pciAddress == 0x80014884);
    CHECK(PciReadByte(BUS_0, DEV_AGP_BRIDGE, 0x87) == 0x87 && bus.pciAddress == 0x8000F084);
    PciWriteDword(BUS_0, DEV_IDE, 0x10, 0x11223344);
    PciWriteByte(BUS_0, DEV_IDE, 0x16, 0x55);
    CHECK(memcmp(&bus.pciConfig[0x0F], "\x0F\x44\x33\x22\x11\x14\x15\x55\x17", 9) == 0);
}

void testBus(void) {
    testTransfers();
    testStuck();
    testTemperatures();
    testMotherboardRevision();
    testSMC();
    testPowerButton();
    testReboot();
    testTrayEvents();
    testBusLock();
    testInterruptTable();
    testInterrupts();
    testPci();
}
