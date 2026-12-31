// SPDX-License-Identifier: GPL-2.0-or-later

#include "HDDSpeedTest.h"
#include "BootFATX.h"
#include "BootIde.h"
#include "BootInterrupts.h"
#include "BootVideo.h"
#include "HDDInfoMenuActions.h"
#include "MenuActions.h"
#include "drivers/usb/sys/xpad.h"
#include "lib/misc/backgroundTasks.h"
#include "lib/misc/print.h"
#include "lib/time/timeManagement.h"
#include "stdlib.h"
#include "string.h"
#include "xblast/menu/misc/ConfirmDialog.h"

// Speed test of UDMA2 to 5, first reading, then writing if the user wants to. The data is compared with PIO, that's slow
// but always right. XBlast OS itself only uses UDMA2.
// The rest of XBlast OS only runs between two steps, or the speed would be too low.

#define SPEED_TEST_SECTORS 256 // In each read, the most that UDMA can do at once
#define SPEED_TEST_SIZE    (SPEED_TEST_SECTORS * 512)
#define SPEED_TEST_TIME    2000 // In ms
#define SPEED_TEST_MB      2048 // Sectors
#define COMPARED_READS     8
#define COMPARED_SECTORS   (COMPARED_READS * SPEED_TEST_SECTORS)

static bool readTestSectors(uint8_t driveId, uint64_t sector, uint8_t* buffer, bool useUDMA) {
    if (useUDMA) {
        return BootIdeReadUDMA(driveId, buffer, sector, SPEED_TEST_SECTORS) == 0;
    }
    for (int i = 0; i < SPEED_TEST_SECTORS; i++) {
        if (BootIdeReadSectorPIO(driveId, &buffer[i * 512], sector + i, 0, 512)) {
            printk("\nUnable to read sector %u with PIO", (uint32_t)sector + i);
            return false;
        }
    }
    return true;
}

// XBlast OS doesn't use the other modes
static void stopUsingUDMA(uint8_t driveId, int mode) {
    if (mode == UDMA_MODE) {
        driveInfo[driveId].udmaFailures = MAX_UDMA_FAILURES; // Better slow than wrong
    }
}

// Reads the same sectors with PIO and UDMA
static bool isDataEqual(uint8_t driveId, uint64_t start, uint8_t* pioData, uint8_t* udmaData, int mode) {
    for (int i = 0; i < COMPARED_READS; i++) {
        const uint64_t sector = start + i * SPEED_TEST_SECTORS;

        runBackgroundTasks();
        if (readTestSectors(driveId, sector, pioData, false) == false) {
            return false;
        }
        for (int j = 0; j < SPEED_TEST_SIZE; j++) { // Everything is wrong until it's read
            udmaData[j] = ~pioData[j];
        }
        if (readTestSectors(driveId, sector, udmaData, true) == false) {
            return false;
        }
        if (memcmp(pioData, udmaData, SPEED_TEST_SIZE) != 0) {
            printk("\nUDMA%d read wrong data at sector %u", mode, (uint32_t)sector);
            stopUsingUDMA(driveId, mode);
            return false;
        }
    }
    return true;
}

// BootIdeSetUDMAMode() has to be called before
static bool compareUDMA(uint8_t driveId, uint8_t* pioData, uint8_t* udmaData, int mode) {
    const uint64_t last = driveInfo[driveId].sectorCount - COMPARED_SECTORS;

    if (isDataEqual(driveId, 0, pioData, udmaData, mode) == false || isDataEqual(driveId, last / 2, pioData, udmaData, mode) == false) {
        return false;
    }
    // Big drives need another command from there on. One of the reads has sectors of both sides.
    if (last > IDE_LBA48_START && isDataEqual(driveId, IDE_LBA48_START - COMPARED_SECTORS / 2 - 100, pioData, udmaData, mode) == false) {
        return false;
    }
    return isDataEqual(driveId, last, pioData, udmaData, mode);
}

// time is in ms
static void printSpeed(uint32_t size, uint32_t time) {
    const uint32_t speed = size / time; // In bytes per ms, the same as KB per second

    printk(" : %u.%u MB/s", speed / 1000, speed % 1000 / 100);
}

static bool showReadSpeed(uint8_t driveId, uint64_t sector, uint8_t* buffer) {
    runBackgroundTasks();

    const uint32_t start = getMS();
    uint32_t       size = 0, time = 0;

    while (time < SPEED_TEST_TIME) {
        if (isPowerButtonPressed) {
            runBackgroundTasks(); // Turns off
        }
        if (readTestSectors(driveId, sector, buffer, true) == false) {
            return false;
        }
        sector += SPEED_TEST_SECTORS;
        size += SPEED_TEST_SIZE;
        time = getElapsedTimeSince(start);
    }
    printSpeed(size, time);
    return true;
}

static bool testReads(uint8_t driveId, uint8_t* pioData, uint8_t* udmaData, int mode) {
    // From another place for each mode, the drive would still have the sectors of the last one in its cache
    const uint64_t start = 512 * (mode - 1) * SPEED_TEST_MB;

    printk("\nReading with UDMA%d", mode);
    return BootIdeSetUDMAMode(driveId, mode) && compareUDMA(driveId, pioData, udmaData, mode) && showReadSpeed(driveId, start, udmaData);
}

static void printModeFailure(uint8_t driveId, int mode) {
    printk("\nUDMA%d doesn't work.", mode);
    if (mode > 2 && driveInfo[driveId].cableConductors != 80) {
        printk(" Does the cable have 80 wires?");
    }
}

static int getFastestMode(uint8_t driveId) {
    int mode = UDMA_MODE;

    while (mode < MAX_UDMA_MODE && (driveInfo[driveId].udmaModes & (1 << (mode + 1)))) {
        mode++;
    }
    return mode;
}

// Returns the fastest mode that works, or 0 if UDMA2 doesn't
static int runReadTest(uint8_t driveId) {
    const int driveMode   = getFastestMode(driveId);
    uint8_t*  buffer      = malloc(2 * SPEED_TEST_SIZE);
    int       workingMode = 0;

    for (int mode = UDMA_MODE; buffer != NULL && mode <= driveMode; mode++) {
        if (testReads(driveId, buffer, &buffer[SPEED_TEST_SIZE], mode) == false) {
            printModeFailure(driveId, mode);
            break; // The next ones are even faster
        }
        workingMode = mode;
    }
    free(buffer);
    BootIdeSetUDMAMode(driveId, UDMA_MODE);

    if (workingMode == 0) {
        printk("\nThe read test failed.");
    } else {
        printk("\nThe data was right up to UDMA%d.", workingMode);
        if (driveMode < MAX_UDMA_MODE) {
            printk(" This drive can't do more than UDMA%d.", driveMode);
        }
    }
    return workingMode;
}

// The writes go to the middle of the cache drive Z:. Games only keep temporary files there, and the old data is
// put back. The first and the last part of the area aren't written, to see if anything ends up in the wrong place.

#define WRITE_TEST_START (SECTOR_CACHE3 + SECTORS_CACHE3 / 2)
#define WRITE_TEST_PARTS 8 // Of SPEED_TEST_SIZE
#define WRITE_TEST_SIZE  (WRITE_TEST_PARTS * SPEED_TEST_SIZE)

static bool isDataChanged; // The old data on Z: isn't back yet

bool        isTestingWrites(void) {
    return isDataChanged;
}

static bool writeTestPart(uint8_t driveId, int part, const uint8_t* area, bool useUDMA) {
    const uint64_t sector = WRITE_TEST_START + part * SPEED_TEST_SECTORS;
    const uint8_t* data   = &area[part * SPEED_TEST_SIZE];

    if (useUDMA) {
        return BootIdeWriteUDMA(driveId, data, sector, SPEED_TEST_SECTORS) == 0;
    }
    return BootIdeWriteMultiplePIO(driveId, data, sector, SPEED_TEST_SECTORS, 1) == 0;
}

// Without the first and the last part
static bool writeTestArea(uint8_t driveId, const uint8_t* area, bool useUDMA) {
    for (int i = 1; i < WRITE_TEST_PARTS - 1; i++) {
        if (writeTestPart(driveId, i, area, useUDMA) == false) {
            return false;
        }
    }
    return true;
}

static bool readTestArea(uint8_t driveId, uint8_t* area) {
    for (int i = 0; i < WRITE_TEST_PARTS; i++) {
        if (readTestSectors(driveId, WRITE_TEST_START + i * SPEED_TEST_SECTORS, &area[i * SPEED_TEST_SIZE], false) == false) {
            return false;
        }
    }
    return true;
}

static bool showWriteSpeed(uint8_t driveId, const uint8_t* area) {
    runBackgroundTasks();

    const uint32_t start = getMS();
    uint32_t       size = 0, time = 0;

    while (time < SPEED_TEST_TIME) {
        if (isPowerButtonPressed || writeTestArea(driveId, area, true) == false) {
            return false;
        }
        size += (WRITE_TEST_PARTS - 2) * SPEED_TEST_SIZE;
        time = getElapsedTimeSince(start);
    }
    if (BootIdeFlushCache(driveId) != 0) { // Only at the end, like when a file is written
        return false;
    }
    time = getElapsedTimeSince(start);
    printSpeed(size, time);
    return true;
}

// Writes newData with UDMA, and reads it with PIO. BootIdeSetUDMAMode() has to be called before.
static bool compareUDMAWrites(uint8_t driveId, const uint8_t* newData, uint8_t* readBack, int mode) {
    if (writeTestArea(driveId, newData, true) == false || BootIdeFlushCache(driveId) != 0 || readTestArea(driveId, readBack) == false) {
        return false;
    }
    if (memcmp(newData, readBack, WRITE_TEST_SIZE) != 0) {
        printk("\nUDMA%d wrote wrong data", mode);
        stopUsingUDMA(driveId, mode);
        return false;
    }
    return true;
}

// The speed is tested with oldData, so that newData changes every byte again the next time
static bool testWrites(uint8_t driveId, const uint8_t* oldData, const uint8_t* newData, uint8_t* readBack, int mode) {
    runBackgroundTasks();
    printk("\nWriting with UDMA%d", mode);
    return BootIdeSetUDMAMode(driveId, mode) && compareUDMAWrites(driveId, newData, readBack, mode) && showWriteSpeed(driveId, oldData);
}

// All of it, in case something ended up in the wrong place
static bool restoreTestArea(uint8_t driveId, const uint8_t* oldData, uint8_t* readBack) {
    for (int i = 0; i < WRITE_TEST_PARTS; i++) {
        runBackgroundTasks();
        if (writeTestPart(driveId, i, oldData, false) == false) {
            return false;
        }
    }
    return BootIdeFlushCache(driveId) == 0 && readTestArea(driveId, readBack) && memcmp(oldData, readBack, WRITE_TEST_SIZE) == 0;
}

// Up to the fastest mode that can read. The power button stops it: the old data has to be back before the SMC cuts the
// power, 5 s later.
static void runWriteTest(uint8_t driveId, int fastestMode) {
    int      workingMode = 0;
    uint8_t* oldData     = malloc(3 * WRITE_TEST_SIZE);
    uint8_t* newData     = oldData + WRITE_TEST_SIZE;
    uint8_t* readBack    = newData + WRITE_TEST_SIZE;

    printk("\n");
    if (oldData == NULL || readTestArea(driveId, oldData) == false) {
        printk("\nThe write test can't start. Nothing was written.");
        free(oldData);
        return;
    }

    memcpy(newData, oldData, WRITE_TEST_SIZE);
    for (int i = SPEED_TEST_SIZE; i < WRITE_TEST_SIZE - SPEED_TEST_SIZE; i++) {
        newData[i] += 1 + (i + i / 512) % 255; // Every byte changes, and every sector is different
    }

    isDataChanged = true;
    for (int mode = UDMA_MODE; mode <= fastestMode && isPowerButtonPressed == false; mode++) {
        if (testWrites(driveId, oldData, newData, readBack, mode) == false) {
            if (isPowerButtonPressed == false) {
                printModeFailure(driveId, mode);
            }
            break;
        }
        workingMode = mode;
    }
    BootIdeSetUDMAMode(driveId, UDMA_MODE);

    if (isPowerButtonPressed) {
        printk("\nThe write test was stopped.");
    } else if (workingMode == 0) {
        printk("\nThe write test failed.");
    } else {
        printk("\nThe data was right up to UDMA%d.", workingMode);
    }
    if (restoreTestArea(driveId, oldData, readBack)) {
        printk(" The old data on Z: is back.");
    } else {
        printk("\nThe old data on Z: couldn't be put back. Please format the cache drives.");
    }
    isDataChanged = false;
    free(oldData);
}

void TestHDDSpeed(void* drive) {
    const uint8_t driveId   = *(uint8_t*)drive;
    const bool    canUDMA   = driveInfo[driveId].udmaModes & (1 << UDMA_MODE);
    bool          hasWrites = false;

    if (canUDMA && driveInfo[driveId].isFATX) { // Only Xbox drives have cache drives
        hasWrites = ConfirmDialog("Also test writes, on the cache drive Z:?");
    }
    showDriveHeader("HDD speed test", driveId);
    textColor = getTheme()->text;
    if (canUDMA == false) {
        printk("\nThis drive can't do UDMA2 or faster.");
    } else {
        const int fastestMode = runReadTest(driveId);

        if (fastestMode != 0 && hasWrites && driveInfo[driveId].exists) {
            runWriteTest(driveId, fastestMode);
        }
    }
    if (driveInfo[driveId].exists) {
        printk("\n\nOutside of this test, XBlast OS uses %s for this drive.", usesUDMA(driveId) ? "UDMA2" : "PIO");
        if (xblastSettings.OSsettings.useUDMA == 0) {
            printk("\nUDMA is turned off in the system settings.");
        }
    }
    ignorePressedButtons(); // Or the result would be gone right away
    UIFooter();
}
