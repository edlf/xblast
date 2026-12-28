#include "boot.h"
#include "consts.h"
#include "i2c.h"
#include "ioports.h"
#include "string.h"
#include "tests.h"
#include "xblast/HardwareIdentifier.h"

static unsigned char  inputByte(unsigned short port);
static unsigned short inputWord(unsigned short port);
static unsigned int   inputDword(unsigned short port);
static void           outputByte(unsigned short port, unsigned char value);
static void           outputWord(unsigned short port, unsigned short value);
static void           outputDword(unsigned short port, unsigned int value);

// The I2C and PCI code, that talks to the hardware below. The makefile hides everything defined here from the other
// tests.
#define IoInputByte              inputByte
#define IoInputWord              inputWord
#define IoInputDword             inputDword
#define IoOutputByte             outputByte
#define IoOutputWord             outputWord
#define IoOutputDword            outputDword
#define getMotherboardRevision() revision
static XboxMotherboardRevision revision;
#include "drivers/pci/i2cio.c"
#include "drivers/pci/pci.c"

#define TICKS_PER_MS 3580
#define STATUS_ERROR 0x04
#define STATUS_DONE  0x10
#define STATUS_BUSY  0x0800
#define GIVE_UP_MS   5000 // A stuck bus works again after this, so that waiting without a limit fails the test

unsigned int xbox_ram;

static struct {
    unsigned int   ticks;
    unsigned int   startTicks;
    bool           isBusy;     // Other traffic that never ends
    bool           isStuck;    // Transfers never end
    int            errorsLeft; // Transfers that fail, -1 = all of them
    unsigned short status;
    unsigned char  address, reg, count;
    unsigned char  data[4];
    int            position; // In data
    int            transferCount;
    unsigned int   registers[256]; // Of any device
    unsigned char  lastWrite[4];

    unsigned int   pciAddress;
    unsigned char  pciConfig[256];
} bus;

static void start(void) {
    memset(&bus, 0, sizeof(bus));
    revision       = XboxMotherboardRevision_1_1;
    bus.ticks      = 0xFFFFFFFF - TICKS_PER_MS; // Starts again from 0 during the test
    bus.startTicks = bus.ticks;
}

static unsigned int elapsedMS(void) {
    return (bus.ticks - bus.startTicks) / TICKS_PER_MS;
}

static bool hasGivenUp(void) {
    return elapsedMS() >= GIVE_UP_MS;
}

static void transfer(unsigned char command) {
    const bool isRead = bus.address & 1;

    bus.transferCount++;
    bus.position = 0;
    if (bus.isStuck && hasGivenUp() == false) {
        return;
    }
    if (bus.errorsLeft != 0) {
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
    bus.status |= STATUS_DONE;
}

static unsigned char inputByte(unsigned short port) {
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

static unsigned short inputWord(unsigned short port) {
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

static unsigned int inputDword(unsigned short port) {
    bus.ticks += 4;
    return (port == 0x8008) ? bus.ticks : 0;
}

static void outputByte(unsigned short port, unsigned char value) {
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

static void outputWord(unsigned short port, unsigned short value) {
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

static void outputDword(unsigned short port, unsigned int value) {
    if (port == 0xcf8) {
        bus.pciAddress = value;
    }
}

void wait_us_blocking(unsigned int us) {
    bus.ticks += us * TICKS_PER_MS / 1000;
}

static void testTransfers(void) {
    unsigned int value = 0;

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
    unsigned int value;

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
    testPci();
}
