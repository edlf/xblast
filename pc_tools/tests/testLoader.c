// SPDX-License-Identifier: GPL-2.0-or-later

#include "boot_rom/2bload.h"
#include "gpu.h"
#include "memory_layout.h"
#include "sha1.h"
#include "tests.h"
#include "unpack.h"

static uint8_t  inputByte(uint16_t port);
static uint16_t inputWord(uint16_t port);
static uint32_t inputDword(uint16_t port);
static void     outputByte(uint16_t port, uint8_t value);
static void     outputWord(uint16_t port, uint16_t value);

// The I2C code of the loader, that talks to the hardware below. The makefile hides everything defined here from the
// other tests.
#define IoInputByte  inputByte
#define IoInputWord  inputWord
#define IoInputDword inputDword
#define IoOutputByte outputByte
#define IoOutputWord outputWord
#include "boot_rom/2bPicResponseAction.c"

#define LOADER_SIZE 3000
#define FLASH_SIZE  (256 * 1024)

static uint8_t  loaderCopy[LOADER_SIZE]; // In RAM
static uint8_t  flashChip[FLASH_SIZE];
static uint8_t  compressedOS[FLASH_SIZE];
static uint8_t  startedOS[4 * 1024 * 1024];
static uint32_t pictureStart;
static int      unpackFailures; // That many times, the result is damaged

static uint32_t unpack(const uint8_t* in, uint32_t inSize, uint8_t* out, uint32_t outMax);
static void     endLoader(void) __attribute__((noreturn));
static void     writeGPU(uint32_t offset, uint32_t value);

// Instead of the fixed addresses of the Xbox
#undef CODE_LOC_START
#undef LPC_FLASH_ADDRESS
#undef LOADER_START
#undef COMPRESSED_OS
#define CODE_LOC_START    (uint32_t)startedOS
#define LPC_FLASH_ADDRESS (uint32_t)flashChip
#define LOADER_START      (uint32_t)loaderCopy
#define COMPRESSED_OS     (uint32_t)compressedOS
#define gpuWrite          writeGPU
#define _size_code_2bl    loaderCopy[LOADER_SIZE]
#define unpackLZMA        unpack
#define startOS           endLoader
#include "boot_rom/2bBootStartBios.c"

#define GIVE_UP_MS 5000 // A stuck bus works again after this, so that waiting without a limit fails the test

static struct {
    uint32_t ticks;
    uint32_t startTicks;
    bool     isBusy;     // Other traffic that never ends
    int      stuckLeft;  // Transfers that never end
    int      errorsLeft; // Transfers that fail
    uint16_t status;
    uint8_t  address, reg, data;
    int      transferCount;
    int      doneCount;
    uint8_t  modchipId, bank; // What the modchip answers
    uint8_t  selectedBank;
} bus;

static bool     isLoaderRunning, isOSStarted;
static intptr_t afterLoader[5];

static void     start(void) {
    bus            = (typeof(bus)){0};
    bus.ticks      = 0xFFFFFFFF - TIMER_TICKS_PER_MS; // Starts again from 0 during the test
    bus.startTicks = bus.ticks;
}

static uint32_t elapsedMS(void) {
    return (bus.ticks - bus.startTicks) / TIMER_TICKS_PER_MS;
}

static uint8_t inputByte(uint16_t port) {
    bus.ticks += 4;
    if (elapsedMS() >= GIVE_UP_MS) {
        bus.status |= I2C_STATUS_DONE;
    }
    switch (port) {
    case I2C_STATUS:
        return bus.status;
    case MODCHIP_ID_REG:
        return bus.modchipId;
    case XODUS_CONTROL:
        return bus.bank;
    default:
        return 0;
    }
}

static uint16_t inputWord(uint16_t port) {
    bus.ticks += 4;
    return (port == I2C_STATUS && bus.isBusy && elapsedMS() < GIVE_UP_MS) ? I2C_STATUS_BUS_BUSY : 0;
}

static uint32_t inputDword(uint16_t port) {
    bus.ticks += 4;
    return (port == TIMER_PORT) ? bus.ticks : 0;
}

static void outputByte(uint16_t port, uint8_t value) {
    bus.ticks += 4;
    switch (port) {
    case I2C_CONTROL:
        bus.transferCount++;
        if (bus.stuckLeft > 0) {
            bus.stuckLeft--;
        } else if (bus.errorsLeft > 0) {
            bus.errorsLeft--;
            bus.status |= I2C_STATUS_ERROR;
        } else {
            bus.doneCount++;
            bus.status |= I2C_STATUS_DONE;
            if (isLoaderRunning) {
                __builtin_longjmp(afterLoader, 1); // The Xbox restarts
            }
        }
        break;
    case I2C_ADDRESS:
        bus.address = value;
        break;
    case I2C_DATA:
        bus.data = value;
        break;
    case I2C_REGISTER:
        bus.reg = value;
        break;
    case XBLAST_CONTROL:
        bus.selectedBank = value;
        break;
    }
}

static void outputWord(uint16_t port, uint16_t value) {
    bus.ticks += 4;
    if (port == I2C_STATUS) {
        bus.status &= ~value;
    }
}

static void writeGPU(uint32_t offset, uint32_t value) {
    CHECK(offset == PCRTC_START);
    pictureStart = value;
}

static uint32_t unpack(const uint8_t* in, uint32_t inSize, uint8_t* out, uint32_t outMax) {
    CHECK(in == compressedOS && out == startedOS && outMax == sizeof(startedOS) && out[inSize] == 0);
    if (unpackFailures > 0) {
        unpackFailures--;
        out[100] = 1; // Must be cleared before the next try
        return 0;
    }
    CHECK(out[100] == 0);
    memcpy(out, in, inSize);
    return inSize;
}

static void endLoader(void) {
    isOSStarted = true;
    __builtin_longjmp(afterLoader, 1);
}

static void addHash(uint8_t* header, const uint8_t* data, uint32_t dataSize, uint32_t size) {
    SHA1Context context;

    SHA1Reset(&context);
    SHA1Input(&context, data, dataSize);
    SHA1Result(&context, header);
    memcpy(&header[SHA1HashSize], &size, sizeof(size));
}

// Like the image builder does
static void prepareFlash(uint32_t osSize) {
    uint8_t* os = &flashChip[BL_END_ADDR];

    start();
    for (uint32_t i = 0; i < sizeof(flashChip); i++) {
        flashChip[i] = i % 251;
    }
    addHash(os, &os[24], osSize, osSize);
    for (uint32_t i = 0; i < sizeof(loaderCopy); i++) {
        loaderCopy[i] = i % 253;
    }
    addHash(loaderCopy, &loaderCopy[24], sizeof(loaderCopy) - 24, sizeof(loaderCopy));
    memset(startedOS, 0xFF, sizeof(startedOS));
    pictureStart   = 0;
    unpackFailures = 0;
}

// Returns true if it starts XBlast OS
static bool runLoader(void) {
    isOSStarted     = false;
    isLoaderRunning = true;
    if (__builtin_setjmp(afterLoader) == 0) {
        BootStartBiosLoader();
    }
    isLoaderRunning = false;
    if (isOSStarted) {
        CHECK(bus.transferCount == 0 && pictureStart == FB_START && startedOS[0x20] == 1);
    }
    return isOSStarted;
}

static bool isRestartedWith(uint8_t command, uint8_t bank) {
    return bus.address == 0x20 && bus.reg == 0x02 && bus.data == command && bus.selectedBank == bank;
}

static void testStarting(void) {
    const uint32_t maxSize = 256 * 1024 - 4096 - BL_END_ADDR - 24;

    startTest("Loader: starts XBlast OS");
    prepareFlash(200000);
    CHECK(runLoader() && memcmp(startedOS, &flashChip[BL_END_ADDR + 24], 0x20) == 0);
    CHECK(memcmp(&startedOS[0x24], &flashChip[BL_END_ADDR + 24 + 0x24], 200000 - 0x24) == 0);
    prepareFlash(50000);
    CHECK(runLoader());
    prepareFlash(maxSize);
    CHECK(runLoader());
    prepareFlash(200000);
    unpackFailures = 9;
    CHECK(runLoader());

    startTest("Loader: refuses a damaged one");
    prepareFlash(49999);
    CHECK(runLoader() == false);
    prepareFlash(maxSize + 1);
    CHECK(runLoader() == false);
    prepareFlash(200000);
    unpackFailures = 10;
    CHECK(runLoader() == false);
    prepareFlash(200000);
    flashChip[BL_END_ADDR + 24 + 199999]++;
    CHECK(runLoader() == false && pictureStart == FB_START);
    prepareFlash(200000);
    loaderCopy[LOADER_SIZE - 1]++;
    CHECK(runLoader() == false && pictureStart == 0);
    prepareFlash(200000);
    loaderCopy[SHA1HashSize]++; // Its size
    CHECK(runLoader() == false);
}

static void testRestarting(void) {
    static const uint8_t xblastIds[] = {MODCHIP_ID_V1, MODCHIP_ID_V1_PRE_EDITION, MODCHIP_ID_XT};

    startTest("Loader: the 512KB bank when XBlast OS is damaged");
    for (int i = 0; i < sizeof(xblastIds); i++) {
        for (int isOSBank = 0; isOSBank < 2; isOSBank++) {
            prepareFlash(0);
            bus.modchipId  = xblastIds[i];
            bus.bank       = isOSBank ? 0x0C : 0x04;
            bus.errorsLeft = 1000; // More than i2cWriteByte() tries
            CHECK(runLoader() == false);
            CHECK(isOSBank ? isRestartedWith(0x01, 0x84) : isRestartedWith(0x40, 0));
        }
    }
    prepareFlash(0);
    bus.modchipId = MODCHIP_ID_X3;
    bus.bank      = 0x0C;
    CHECK(runLoader() == false && isRestartedWith(0x40, 0));
}

void testLoader(void) {
    testStarting();
    testRestarting();

    startTest("Loader: restart command");
    start();
    CHECK(i2cWriteByte(0x10, 0x02, 0x40) == ERR_SUCCESS);
    CHECK(bus.address == 0x20 && bus.reg == 0x02 && bus.data == 0x40 && bus.transferCount == 1);

    start();
    bus.errorsLeft = 3; // Tries again
    CHECK(i2cWriteByte(0x10, 0x02, 0x40) == ERR_SUCCESS && bus.transferCount == 4);
    bus.errorsLeft = 1000;
    CHECK(i2cWriteByte(0x10, 0x02, 0x40) == ERR_I2C_ERROR_BUS);

    startTest("Loader: stuck bus");
    start();
    bus.isBusy = true;
    CHECK(i2cWriteByte(0x10, 0x02, 0x40) == ERR_I2C_ERROR_TIMEOUT && bus.transferCount == 0);
    CHECK(elapsedMS() >= 35 && elapsedMS() < 100);

    start();
    bus.stuckLeft = 2;
    CHECK(i2cWriteByte(0x10, 0x02, 0x40) == ERR_I2C_ERROR_TIMEOUT);
    CHECK(elapsedMS() >= 35 && elapsedMS() < 100);
    CHECK(i2cWriteByte(0x10, 0x02, 0x40) == ERR_I2C_ERROR_TIMEOUT);
    CHECK(i2cWriteByte(0x10, 0x02, 0x40) == ERR_SUCCESS && bus.doneCount == 1); // How the loader uses it
}
