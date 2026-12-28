#include "boot_rom/2bload.h"
#include "tests.h"

static unsigned char  inputByte(unsigned short port);
static unsigned short inputWord(unsigned short port);
static unsigned int   inputDword(unsigned short port);
static void           outputByte(unsigned short port, unsigned char value);
static void           outputWord(unsigned short port, unsigned short value);

// The I2C code of the loader, that talks to the hardware below. The makefile hides everything defined here from the
// other tests.
#define IoInputByte  inputByte
#define IoInputWord  inputWord
#define IoInputDword inputDword
#define IoOutputByte outputByte
#define IoOutputWord outputWord
#include "boot_rom/2bPicResponseAction.c"

#define TICKS_PER_MS 3580
#define STATUS_ERROR 0x04
#define STATUS_DONE  0x10
#define STATUS_BUSY  0x0800
#define GIVE_UP_MS   5000 // A stuck bus works again after this, so that waiting without a limit fails the test

static struct {
    unsigned int   ticks;
    unsigned int   startTicks;
    bool           isBusy;     // Other traffic that never ends
    int            stuckLeft;  // Transfers that never end
    int            errorsLeft; // Transfers that fail
    unsigned short status;
    unsigned char  address, reg, data;
    int            transferCount;
    int            doneCount;
} bus;

static void start(void) {
    bus            = (typeof(bus)){0};
    bus.ticks      = 0xFFFFFFFF - TICKS_PER_MS; // Starts again from 0 during the test
    bus.startTicks = bus.ticks;
}

static unsigned int elapsedMS(void) {
    return (bus.ticks - bus.startTicks) / TICKS_PER_MS;
}

static unsigned char inputByte(unsigned short port) {
    bus.ticks += 4;
    if (elapsedMS() >= GIVE_UP_MS) {
        bus.status |= STATUS_DONE;
    }
    return (port == I2C_IO_BASE + 0) ? bus.status : 0;
}

static unsigned short inputWord(unsigned short port) {
    bus.ticks += 4;
    return (port == I2C_IO_BASE + 0 && bus.isBusy && elapsedMS() < GIVE_UP_MS) ? STATUS_BUSY : 0;
}

static unsigned int inputDword(unsigned short port) {
    bus.ticks += 4;
    return (port == 0x8008) ? bus.ticks : 0;
}

static void outputByte(unsigned short port, unsigned char value) {
    bus.ticks += 4;
    switch (port) {
    case I2C_IO_BASE + 2:
        bus.transferCount++;
        if (bus.stuckLeft > 0) {
            bus.stuckLeft--;
        } else if (bus.errorsLeft > 0) {
            bus.errorsLeft--;
            bus.status |= STATUS_ERROR;
        } else {
            bus.doneCount++;
            bus.status |= STATUS_DONE;
        }
        break;
    case I2C_IO_BASE + 4:
        bus.address = value;
        break;
    case I2C_IO_BASE + 6:
        bus.data = value;
        break;
    case I2C_IO_BASE + 8:
        bus.reg = value;
        break;
    }
}

static void outputWord(unsigned short port, unsigned short value) {
    bus.ticks += 4;
    if (port == I2C_IO_BASE + 0) {
        bus.status &= ~value;
    }
}

void testLoader(void) {
    startTest("Loader: restart command");
    start();
    CHECK(I2CTransmitWord(0x10, 0x0240) == ERR_SUCCESS);
    CHECK(bus.address == 0x20 && bus.reg == 0x02 && bus.data == 0x40 && bus.transferCount == 1);

    start();
    bus.errorsLeft = 3; // Tries again
    CHECK(I2CTransmitWord(0x10, 0x0240) == ERR_SUCCESS && bus.transferCount == 4);
    bus.errorsLeft = 1000;
    CHECK(I2CTransmitWord(0x10, 0x0240) == ERR_I2C_ERROR_BUS);

    startTest("Loader: stuck bus");
    start();
    bus.isBusy = true;
    CHECK(I2CTransmitWord(0x10, 0x0240) == ERR_I2C_ERROR_TIMEOUT && bus.transferCount == 0);
    CHECK(elapsedMS() >= 35 && elapsedMS() < 100);

    start();
    bus.stuckLeft = 2;
    CHECK(I2CTransmitWord(0x10, 0x0240) == ERR_I2C_ERROR_TIMEOUT);
    CHECK(elapsedMS() >= 35 && elapsedMS() < 100);
    CHECK(I2CTransmitWord(0x10, 0x0240) == ERR_I2C_ERROR_TIMEOUT);
    CHECK(I2CTransmitWord(0x10, 0x0240) == ERR_SUCCESS && bus.doneCount == 1); // How the loader uses it
}
