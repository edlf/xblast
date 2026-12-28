// SPDX-License-Identifier: GPL-2.0-or-later

#include "BootIde.h"
#include "BootVideo.h"
#include "boot.h"
#include "consts.h"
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
#define BootIdeStandby()         (isDriveStopped = true)
#define BootIdePark()            (isDriveParked = true)
static XboxMotherboardRevision revision;
static bool                    isFlashing, isDriveStopped, isDriveParked;
#include "drivers/pci/BootInterrupts.c"
#include "drivers/pci/i2cio.c"
#include "drivers/pci/pci.c"

#define TICKS_PER_MS 3580
#define STATUS_ERROR 0x04
#define STATUS_DONE  0x10
#define STATUS_BUSY  0x0800
#define GIVE_UP_MS   5000 // A stuck bus works again after this, so that waiting without a limit fails the test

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
} bus;

static void start(void) {
    memset(&bus, 0, sizeof(bus));
    revision       = XboxMotherboardRevision_1_1;
    bus.ticks      = 0xFFFFFFFF - TICKS_PER_MS; // Starts again from 0 during the test
    bus.startTicks = bus.ticks;
}

static uint32_t elapsedMS(void) {
    return (bus.ticks - bus.startTicks) / TICKS_PER_MS;
}

static bool hasGivenUp(void) {
    return elapsedMS() >= GIVE_UP_MS;
}

static void transfer(uint8_t command) {
    const bool isRead = bus.address & 1;

    bus.transferCount++;
    bus.position = 0;
    if (bus.isStuck && hasGivenUp() == false) {
        return;
    }
    if (bus.errorsLeft != 0 || (bus.missingAddress != 0 && bus.address >> 1 == bus.missingAddress)) {
        bus.errorsLeft -= bus.errorsLeft > 0;
        bus.status |= STATUS_ERROR;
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
    bus.status |= STATUS_DONE;
}

static uint8_t inputByte(uint16_t port) {
    bus.ticks += 4;
    switch (port) {
    case I2C_IO_BASE + 0:
        if (bus.isStuck && hasGivenUp()) {
            bus.status |= STATUS_DONE;
        }
        return bus.status;
    case I2C_IO_BASE + 6:
        return (bus.position == 0 && bus.count == 4 && bus.reg >= 0xC0) ? 4 : bus.data[0];
    case I2C_IO_BASE + 9:
        return bus.data[bus.position++ & 3];
    }
    return 0;
}

static uint16_t inputWord(uint16_t port) {
    bus.ticks += 4;
    if (port == I2C_IO_BASE + 0) {
        return bus.status | ((bus.isBusy && hasGivenUp() == false) ? STATUS_BUSY : 0);
    }
    if (port == I2C_IO_BASE + 6) {
        return bus.data[0] | bus.data[1] << 8;
    }
    if (port >= 0xcfc && port <= 0xcfe) {
        const int offset = (bus.pciAddress & 0xfc) + port - 0xcfc;

        return bus.pciConfig[offset] | bus.pciConfig[offset + 1] << 8;
    }
    return 0;
}

static uint32_t inputDword(uint16_t port) {
    bus.ticks += 4;
    return (port == 0x8008) ? bus.ticks : 0;
}

static void outputByte(uint16_t port, uint8_t value) {
    bus.ticks += 4;
    switch (port) {
    case I2C_IO_BASE + 2:
        transfer(value);
        break;
    case I2C_IO_BASE + 4:
        bus.address  = value;
        bus.position = 0;
        break;
    case I2C_IO_BASE + 8:
        bus.reg = value;
        break;
    case I2C_IO_BASE + 9:
        bus.data[bus.position++ & 3] = value;
        break;
    }
}

static void outputWord(uint16_t port, uint16_t value) {
    bus.ticks += 4;
    if (port == I2C_IO_BASE + 0) {
        bus.status &= ~value;
    } else if (port == I2C_IO_BASE + 6 && bus.position == 0) {
        bus.data[0] = value;
        bus.data[1] = value >> 8;
    } else if (port >= 0xcfc && port <= 0xcfe) {
        const int offset          = (bus.pciAddress & 0xfc) + port - 0xcfc;

        bus.pciConfig[offset]     = value;
        bus.pciConfig[offset + 1] = value >> 8;
    }
}

static void outputDword(uint16_t port, uint32_t value) {
    if (port == 0xcf8) {
        bus.pciAddress = value;
    }
}

void wait_us_blocking(uint32_t us) {
    bus.ticks += us * TICKS_PER_MS / 1000;
}

static void testTransfers(void) {
    uint32_t value = 0;

    startTest("I2C: reads and writes");
    start();
    bus.registers[0x20] = 0x89ABCDEF;
    CHECK(ReadfromSMBus(0x10, 0x20, 1, &value) == ERR_SUCCESS && value == 0xEF);
    CHECK(ReadfromSMBus(0x10, 0x20, 2, &value) == ERR_SUCCESS && value == 0xCDEF);
    CHECK(ReadfromSMBus(0x10, 0x20, 4, &value) == ERR_SUCCESS && value == 0x89ABCDEF);
    CHECK(I2CTransmitByteGetReturn(0x10, 0x20) == 0xEF);
    CHECK(WriteToSMBus(0x10, 0x20, 4, 0x12345678) == ERR_SUCCESS && memcmp(bus.lastWrite, "\x78\x56\x34\x12", 4) == 0);
    CHECK(WriteToSMBus(0x10, 0x20, 1, 0x55) == ERR_SUCCESS && bus.lastWrite[0] == 0x55);

    bus.errorsLeft = 3; // Tries again
    CHECK(ReadfromSMBus(0x10, 0x20, 1, &value) == ERR_SUCCESS && value == 0xEF);
    bus.errorsLeft = -1;
    CHECK(ReadfromSMBus(0x10, 0x20, 1, &value) == ERR_I2C_ERROR_BUS);
    CHECK(WriteToSMBus(0x10, 0x20, 1, 0) == ERR_I2C_ERROR_BUS);
    CHECK(I2CTransmitByteGetReturn(0x10, 0x20) == ERR_I2C_ERROR_BUS);
}

static void testStuck(void) {
    uint32_t value;

    startTest("I2C: stuck bus");
    for (int i = 0; i < 2; i++) {
        start();
        bus.isBusy  = i == 0;
        bus.isStuck = i == 1;
        CHECK(ReadfromSMBus(0x10, 0x20, 1, &value) == ERR_I2C_ERROR_TIMEOUT);
        CHECK(elapsedMS() >= 35 && elapsedMS() < 100);
        CHECK(WriteToSMBus(0x10, 0x20, 1, 0) == ERR_I2C_ERROR_TIMEOUT);
        CHECK(I2CTransmitByteGetReturn(0x10, 0x20) == ERR_I2C_ERROR_BUS); // The callers only know this one
        CHECK(elapsedMS() < 300);
        CHECK(bus.transferCount == (bus.isStuck ? 3 : 0));

        bus.isBusy = bus.isStuck = false;
        CHECK(ReadfromSMBus(0x10, 0x20, 1, &value) == ERR_SUCCESS);
    }
}

static void testTemperatures(void) {
    int temperature;

    startTest("I2C: temperatures");
    start();
    bus.registers[0x01] = 45;
    bus.registers[0x0A] = 40;
    CHECK(I2CGetCPUTemperature(&temperature) && temperature == 45);
    CHECK(I2CGetBoardTemperature(&temperature) && temperature == 40);

    revision            = XboxMotherboardRevision_1_6;
    bus.registers[0xC1] = 0xFFFF3780; // 55.5 degrees
    CHECK(I2CGetCPUTemperature(&temperature) && temperature == 55);
    CHECK(I2CGetBoardTemperature(&temperature) && temperature == 32);

    for (int i = 0; i < 4; i++) {
        start();
        revision       = (i & 1) ? XboxMotherboardRevision_1_6 : XboxMotherboardRevision_1_1;
        bus.isStuck    = i & 2;
        bus.errorsLeft = -1;
        CHECK(I2CGetCPUTemperature(&temperature) == false);
        CHECK(I2CGetBoardTemperature(&temperature) == false);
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
    return I2CGetXboxMBRev();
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
    CHECK(I2CGetXboxMBRev() == XboxMotherboardRevision_UNKNOWN);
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
    IntHandlerCSmc();
    CHECK(writtenToSMC(0x0D) == 2);
    CHECK(bus.transferCount == 2);  // Nothing else is written
    CHECK(isDriveStopped == false); // Not from the interrupt

    CHECK(runMainLoop() == false);
    CHECK(isDriveStopped == false);
    isFlashing     = false;
    bus.errorsLeft = 60; // More than the retries of a single write
    CHECK(runMainLoop());
    CHECK(isDriveStopped);
}

static bool isPowerCutBy(void (*function)(void), uint8_t value) {
    isDriveStopped = isDriveParked = false;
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
    CHECK(isPowerCutBy(I2CRebootSlow, SMC_POWER_CYCLE) == false && isDriveParked == false);
    isFlashing = false;
    CHECK(isPowerCutBy(I2CRebootSlow, SMC_POWER_CYCLE) && isDriveParked && isDriveStopped == false); // Stopping it is slow
    CHECK(isPowerCutBy(I2CRebootQuick, SMC_POWER_RESET) && isDriveParked == false && isDriveStopped == false);
    CHECK(isPowerCutBy(I2CPowerOff, SMC_POWER_OFF) && isDriveStopped);
}

static void testTrayEvents(void) {
    startTest("I2C: tray events");
    start();
    isPowerButtonPressed                    = false;
    bus.registers[SMC_REG_INTERRUPT_REASON] = 0x04; // It opens
    IntHandlerCSmc();
    CHECK(writtenToSMC(0x0D) == 4);
    CHECK(traystate == ETS_OPEN_OR_OPENING);

    bus.registers[SMC_REG_INTERRUPT_REASON] = 0x20; // Its button
    IntHandlerCSmc();
    CHECK(writtenToSMC(0x0C) == 0);
    CHECK(isPowerButtonPressed == false);
}

static void testPci(void) {
    startTest("PCI: 16 bit registers");
    start();
    for (int i = 0; i < sizeof(bus.pciConfig); i++) {
        bus.pciConfig[i] = i;
    }
    CHECK(PciReadWord(0, 4, 0, 4) == 0x0504);
    CHECK(PciReadWord(0, 4, 0, 6) == 0x0706);
    PciWriteWord(0, 4, 0, 4, 0x1122);
    PciWriteWord(0, 4, 0, 10, 0x3344);
    CHECK(memcmp(&bus.pciConfig[4], "\x22\x11\x06\x07\x08\x09\x44\x33\x0C", 9) == 0);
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
    testPci();
}
