// SPDX-License-Identifier: GPL-2.0-or-later

// The other tests replace the whole driver. This has its own copy, that talks to the drives of fakeDrive.c
#define driveInfo ideInfo

#include "BootEEPROM.h"
#include "BootIde.h"
#include "fakeDrive.h"
#include "fakes.h"
#include "ioports.h"
#include "lib/time/timeManagement.h"
#include "pci.h"
#include "string.h"
#include "tests.h"

static uint32_t pciTimings, ticks;

static void     setPciTimings(uint32_t value) {
    pciTimings = value;
}

// Only the timer is read this way. Every read takes 1 ms.
static uint32_t inputTicks(uint16_t port) {
    CHECK(port == TIMER_PORT);
    return ticks += TIMER_TICKS_PER_MS;
}

#define IoInputByte                               fakeInputByte
#define IoInputWord                               fakeInputWord
#define IoInputDword                              inputTicks
#define IoOutputByte                              fakeOutputByte
#define IoOutputWord                              fakeOutputWord
#define PciWriteDword(bus, dev, func, reg, value) setPciTimings(value)
#define wait_ms(ms)
#define wait_us_blocking(us)
#define BootIdeReadSector    ideReadSector
#define BootIdeWriteSector   ideWriteSector
#define BootIdeWriteMultiple ideWriteMultiple
#define BootIdeFlushCache    ideFlushCache
#define BootIdeStandby       ideStandby
#include "drivers/ide/BootIde.c"

static uint8_t written[256 * 512], readBack[2048];

static void    start(void) {
    resetXbox(NO_MODCHIP, false);
    resetDrives();
    for (int i = 0; i < sizeof(written); i++) {
        written[i] = i * 7 + i / 512;
    }
}

static void testDetection(void) {
    startTest("IDE: detection of the drives");
    start();
    BootIdeInit();
    CHECK(ideInfo[0].exists && ideInfo[0].isAtapi == false);
    CHECK(strcmp((char*)ideInfo[0].model, "FAKE HARD DRIVE") == 0);
    CHECK(strcmp((char*)ideInfo[0].serial, "HDD-SERIAL") == 0);
    CHECK(ideInfo[0].sectorCount == 0x74700000);
    CHECK(ideInfo[0].hasLBA);
    CHECK(ideInfo[0].sectorsPerBlock == 16);
    CHECK(ideInfo[0].cableConductors == 80 && ideInfo[1].cableConductors == 80);
    CHECK(ideInfo[0].hasSMART && ideInfo[0].isSMARTEnabled);
    CHECK(drives[0].transferMode == 0x09 && pciTimings == 0x65656565);
    CHECK(ideInfo[1].exists && ideInfo[1].isAtapi);
    CHECK(drives[1].needsAttention == false);

    start();
    drives[0].identify[67] = 600;
    drives[1].exists       = false;
    BootIdeInit();
    CHECK(drives[0].transferMode == 0x08 && pciTimings == 0xA8A8A8A8);
    CHECK(ideInfo[0].exists && ideInfo[1].exists == false);
    CHECK(ideReadSector(0, readBack, 5, 0, 512) == 0); // The master is selected again
    CHECK(ideReadSector(1, readBack, 5, 0, 512) == 4);
    CHECK(ideReadSector(2, readBack, 5, 0, 512) == 1);
}

// XBlast has to start anyway, with the hard drive
static void testBrokenDVDDrive(void) {
    static const uint8_t hanging[] = {IDE_CMD_IDENTIFY, IDE_CMD_PACKET_IDENTIFY, IDE_CMD_ATAPI_PACKET};

    startTest("IDE: a DVD drive that doesn't answer");
    for (int i = 0; i < sizeof(hanging); i++) {
        start();
        drives[1].hangingCommand  = hanging[i];
        const uint32_t startTicks = ticks;
        BootIdeInit();
        CHECK((ticks - startTicks) / TIMER_TICKS_PER_MS >= 30000 && (ticks - startTicks) / TIMER_TICKS_PER_MS < 33000);
        CHECK(ideInfo[0].exists && ideReadSector(0, readBack, 5, 0, 512) == 0);
        CHECK(ideInfo[1].exists == (hanging[i] == IDE_CMD_ATAPI_PACKET));
    }

    start();
    drives[1].isAlwaysAsking  = true;
    const uint32_t startTicks = ticks;
    BootIdeInit();
    CHECK((ticks - startTicks) / TIMER_TICKS_PER_MS < 1000);
    CHECK(ideInfo[1].exists && ideReadSector(0, readBack, 5, 0, 512) == 0);

    // Without one it doesn't wait at all
    start();
    drives[1].exists            = false;
    const uint32_t withoutDrive = ticks;
    BootIdeInit();
    CHECK((ticks - withoutDrive) / TIMER_TICKS_PER_MS < 1000);
}

static void testSectors(void) {
    static const uint64_t sectors[] = {0, 1, 0x123456, 0x0FFFFFFF, 0x10000000, 0x74600000, 0x123456789ABCull};
    static const uint8_t  counts[]  = {1, 15, 16, 17, 48};

    startTest("IDE: read and write sectors");
    start();
    BootIdeInit();
    for (int i = 0; i < sizeof(sectors) / sizeof(sectors[0]); i++) {
        CHECK(ideWriteSector(0, &written[i * 512], sectors[i], 1) == 0);
        CHECK(drives[0].lastSector == sectors[i] && drives[0].lastCount == 1);
        CHECK(drives[0].lastCommand == (sectors[i] >= 0x10000000 ? IDE_CMD_WRITE_EXT : IDE_CMD_WRITE));
        CHECK(ideReadSector(0, readBack, sectors[i], 0, 512) == 0);
        CHECK(memcmp(readBack, &written[i * 512], 512) == 0);
        CHECK(ideReadSector(0, readBack, sectors[i], 100, 50) == 0);
        CHECK(memcmp(readBack, &written[i * 512 + 100], 50) == 0);

        for (int j = 0; j < sizeof(counts); j++) {
            CHECK(ideWriteMultiple(0, written, sectors[i], counts[j], 1) == 0);
            CHECK(drives[0].lastSector == sectors[i] && drives[0].lastCount == counts[j]);
            for (int k = 0; k < counts[j]; k++) {
                CHECK(memcmp(getFakeSector(&drives[0], sectors[i] + k), &written[k * 512], 512) == 0);
            }
        }
    }

    // The most that fits in a command, with 28 and 48 bits. 0 is the same as 256.
    CHECK(ideWriteMultiple(0, written, 1000, 256, 1) == 0 && drives[0].lastCount == 256);
    CHECK(ideWriteMultiple(0, written, 0x20000000, 256, 1) == 0 && drives[0].lastCount == 256);
    CHECK(ideWriteMultiple(0, written, 0x0FFFFF80, 0, 1) == 0 && drives[0].lastCount == 256);
    CHECK(drives[0].lastCommand == IDE_CMD_WRITE_MULTIPLE_EXT);

    CHECK(ideFlushCache(0) == 0 && drives[0].flushCount == 1);

    // Old drives: no LBA, and a sector at a time
    start();
    drives[0].identify[47] = 0;
    drives[0].identify[49] = 0;
    BootIdeInit();
    CHECK(ideInfo[0].hasLBA == false);
    CHECK(ideWriteMultiple(0, written, 123456, 5, 1) == 0);
    CHECK(drives[0].lastSector == 123460 && drives[0].lastCommand == IDE_CMD_WRITE);
    CHECK(ideReadSector(0, readBack, 123458, 0, 512) == 0 && memcmp(readBack, &written[2 * 512], 512) == 0);
}

static void testStandby(void) {
    static const uint8_t hanging[] = {IDE_CMD_CACHE_FLUSH_EXT, IDE_CMD_STANDBY_IMMEDIATE};

    startTest("IDE: standby before the power is cut");
    start();
    BootIdeInit();
    drives[1].lastCommand = 0;
    ideStandby();
    CHECK(drives[0].flushCount == 1 && drives[0].standbyCount == 1);
    CHECK(drives[0].lastCommand == IDE_CMD_STANDBY_IMMEDIATE); // After the flush
    CHECK(drives[1].lastCommand == 0);                         // Nothing for the DVD drive

    // Still stops if it can't flush
    start();
    BootIdeInit();
    drives[0].refusedCommand = IDE_CMD_CACHE_FLUSH_EXT;
    ideStandby();
    CHECK(drives[0].flushCount == 0 && drives[0].standbyCount == 1);

    // No drives
    start();
    drives[0].exists = drives[1].exists = false;
    BootIdeInit();
    ideStandby();
    CHECK(drives[0].standbyCount == 0 && drives[1].standbyCount == 0);

    // A drive that never answers can't prevent the power off. The timer starts again from 0 meanwhile.
    for (int i = 0; i < sizeof(hanging); i++) {
        start();
        BootIdeInit();
        drives[0].hangingCommand  = hanging[i];
        ticks                     = 0xFFFFFFFF - TIMER_TICKS_PER_MS * 5000;
        const uint32_t startTicks = ticks;
        ideStandby();
        CHECK(drives[0].lastCommand == hanging[i]);
        CHECK((ticks - startTicks) / TIMER_TICKS_PER_MS >= 9900 && (ticks - startTicks) / TIMER_TICKS_PER_MS < 11000);
    }
}

static void testErrors(void) {
    startTest("IDE: errors");
    start();
    BootIdeInit();

    drives[0].blocksWritten = 0;
    drives[0].failingWrites = 1;
    CHECK(ideWriteMultiple(0, written, 100, 64, 1) != 0);
    CHECK(drives[0].blocksWritten == 0); // Nothing more was sent
    drives[0].failingWrites = 2;
    CHECK(ideWriteMultiple(0, written, 100, 64, 3) == 0);
    CHECK(drives[0].blocksWritten == 4);
    drives[0].failingWrites = 1;
    CHECK(ideWriteSector(0, written, 100, 1) != 0);
    drives[0].failingWrites = 1;
    CHECK(ideWriteSector(0, written, 100, 2) == 0);
    drives[0].failingCommands = 1;
    CHECK(ideWriteSector(0, written, 100, 2) != 0);

    // A drive that refuses SET MULTIPLE is still used with LBA, other sectors would be written without it
    start();
    drives[0].refusedCommand = IDE_CMD_SET_MULTIPLE_MODE;
    BootIdeInit();
    CHECK(ideInfo[0].exists);
    CHECK(ideWriteSector(0, written, 0x0ABCDEF0, 1) == 0 && drives[0].lastSector == 0x0ABCDEF0);
    CHECK(ideWriteMultiple(0, written, 1000, 5, 1) == 0 && drives[0].lastSector == 1004); // One by one
    CHECK(drives[0].transferMode == 0x09 && ideInfo[0].hasSMART);                         // The rest was done too
}

static void testPasswords(void) {
    uint8_t password[32] = {0};

    startTest("IDE: passwords");
    start();
    BootIdeInit();
    CHECK(CalculateDrivePassword(0, password, (uint8_t*)&eeprom) == 0);
    CHECK(BootIdeSetPassword(0, password) == 0);
    CHECK(hasDrivePassword(0));
    CHECK(memcmp(drives[0].password, password, 32) == 0);
    CHECK(memcmp(drives[0].masterPassword, "TEAMASSEMBLY\0", 13) == 0);

    // An error before doesn't matter
    drives[0].failingCommands = 1;
    CHECK(ideReadSector(0, readBack, 5, 0, 512) != 0);
    CHECK(BootIdeSetPassword(0, password) == 0);

    // After a power off
    drives[0].identify[128] |= 0x0004;
    BootIdeInit();
    CHECK(isDriveLocked(0) == false);

    CHECK(BootIdeSendPassword(0, IDE_CMD_SECURITY_DISABLE, "WRONG", true) != 0);
    CHECK(hasDrivePassword(0));
    CHECK(BootIdeSendPassword(0, IDE_CMD_SECURITY_DISABLE, "TEAMASSEMBLY", true) == 0);
    CHECK(hasDrivePassword(0) == false);

    // Locked with another EEPROM
    drives[0].identify[128] |= 0x0006;
    drives[0].password[0] ^= 1;
    BootIdeInit();
    CHECK(ideInfo[0].exists && isDriveLocked(0));
}

static void testSMART(void) {
    startTest("IDE: S.M.A.R.T.");
    start();
    BootIdeInit();
    CHECK(driveGetSMARTStatus(0) == 0);
    drives[0].isFailing = true;
    CHECK(driveGetSMARTStatus(0) == 1);
    CHECK(driveSetSMART(0, false) && ideInfo[0].isSMARTEnabled == false);
    CHECK(driveSetSMART(0, true) && ideInfo[0].isSMARTEnabled);
    CHECK(driveSMARTReadData(0, SMART_READ_VALUES, readBack) && readBack[1] == 7 + 0xD0);
    drives[0].failingCommands = 1;
    CHECK(driveSMARTReadData(0, SMART_READ_THRESHOLDS, readBack) == false);
}

static void testDVD(void) {
    startTest("IDE: DVD drive");
    start();
    BootIdeInit();
    memcpy(getFakeSector(&drives[1], 0x12345), written, 2048);
    CHECK(ideReadSector(1, readBack, 0x12345, 0, 2048) == 0);
    CHECK(memcmp(readBack, written, 2048) == 0);
    CHECK(ideReadSector(1, readBack, 0x12345, 0, 512) != 0);

    // The registers still have what the other drive got
    CHECK(driveSMARTReadData(0, SMART_READ_THRESHOLDS, readBack));
    CHECK(ideReadSector(1, readBack, 0x12345, 0, 2048) == 0);

    drives[1].needsAttention = true; // Another disc
    CHECK(ideReadSector(1, readBack, 0x12345, 0, 2048) != 0);
    CHECK(ideReadSector(1, readBack, 0x12345, 0, 2048) == 0);
}

void testIde(void) {
    testDetection();
    testBrokenDVDDrive();
    testSectors();
    testStandby();
    testErrors();
    testPasswords();
    testSMART();
    testDVD();
}
