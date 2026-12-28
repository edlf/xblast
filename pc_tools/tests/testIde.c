// SPDX-License-Identifier: GPL-2.0-or-later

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
    CHECK(port == 0x8008);
    return ticks += 3580;
}

// The other tests replace the whole driver. This has its own copy, that talks to the drives of fakeDrive.c
#define IoInputByte                               fakeInputByte
#define IoInputWord                               fakeInputWord
#define IoInputDword                              inputTicks
#define IoOutputByte                              fakeOutputByte
#define IoOutputWord                              fakeOutputWord
#define PciWriteDword(bus, dev, func, reg, value) setPciTimings(value)
#define wait_ms(ms)
#define wait_us_blocking(us)
#define tsaHarddiskInfo      ideInfo
#define BootIdeReadSector    ideReadSector
#define BootIdeWriteSector   ideWriteSector
#define BootIdeWriteMultiple ideWriteMultiple
#define BootIdeFlushCache    ideFlushCache
#define BootIdeStandby       ideStandby
#define BootIdePark          idePark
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
    CHECK(ideInfo[0].m_fDriveExists && ideInfo[0].m_fAtapi == false);
    CHECK(strcmp((char*)ideInfo[0].m_szIdentityModelNumber, "FAKE HARD DRIVE") == 0);
    CHECK(strcmp((char*)ideInfo[0].m_szSerial, "HDD-SERIAL") == 0);
    CHECK(ideInfo[0].m_dwCountSectorsTotal == 0x74700000);
    CHECK(ideInfo[0].m_bLbaMode == IDE_DH_LBA);
    CHECK(ideInfo[0].m_maxBlockTransfer == 16);
    CHECK(ideInfo[0].m_bCableConductors == 80 && ideInfo[1].m_bCableConductors == 80);
    CHECK(ideInfo[0].m_fHasSMARTcapabilities && ideInfo[0].m_fSMARTEnabled);
    CHECK(drives[0].transferMode == 0x09 && pciTimings == 0x65656565);
    CHECK(ideInfo[1].m_fDriveExists && ideInfo[1].m_fAtapi);
    CHECK(drives[1].needsAttention == false);

    start();
    drives[0].identify[67] = 600;
    drives[1].exists       = false;
    BootIdeInit();
    CHECK(drives[0].transferMode == 0x08 && pciTimings == 0xA8A8A8A8);
    CHECK(ideInfo[0].m_fDriveExists && ideInfo[1].m_fDriveExists == false);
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
        CHECK((ticks - startTicks) / 3580 >= 30000 && (ticks - startTicks) / 3580 < 33000);
        CHECK(ideInfo[0].m_fDriveExists && ideReadSector(0, readBack, 5, 0, 512) == 0);
        CHECK(ideInfo[1].m_fDriveExists == (hanging[i] == IDE_CMD_ATAPI_PACKET));
    }

    start();
    drives[1].isAlwaysAsking  = true;
    const uint32_t startTicks = ticks;
    BootIdeInit();
    CHECK((ticks - startTicks) / 3580 < 1000);
    CHECK(ideInfo[1].m_fDriveExists && ideReadSector(0, readBack, 5, 0, 512) == 0);

    // Without one it doesn't wait at all
    start();
    drives[1].exists            = false;
    const uint32_t withoutDrive = ticks;
    BootIdeInit();
    CHECK((ticks - withoutDrive) / 3580 < 1000);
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
        CHECK(drives[0].lastCommand == (sectors[i] >= 0x10000000 ? IDE_CMD_WRITE_EXT : IDE_CMD_WRITE_MULTI_RETRY));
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
    CHECK(ideInfo[0].m_bLbaMode == IDE_DH_CHS);
    CHECK(ideWriteMultiple(0, written, 123456, 5, 1) == 0);
    CHECK(drives[0].lastSector == 123460 && drives[0].lastCommand == IDE_CMD_WRITE_MULTI_RETRY);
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
        ticks                     = 0xFFFFFFFF - 3580 * 5000;
        const uint32_t startTicks = ticks;
        ideStandby();
        CHECK(drives[0].lastCommand == hanging[i]);
        CHECK((ticks - startTicks) / 3580 >= 9900 && (ticks - startTicks) / 3580 < 11000);
    }
}

static void startWithUnload(uint16_t word84) {
    start();
    drives[0].identify[84] = word84;
    BootIdeInit();
}

static void testPark(void) {
    startTest("IDE: parked before the power is cut for a moment");
    startWithUnload(0x6003);
    drives[1].lastCommand = 0;
    idePark();
    CHECK(drives[0].flushCount == 1 && drives[0].unloadCount == 1 && drives[0].standbyCount == 0);
    CHECK(drives[0].lastCommand == IDE_CMD_IDLE_IMMEDIATE); // After the flush
    CHECK(drives[1].lastCommand == 0);

    // Still stopped to turn the power off
    startWithUnload(0x6003);
    ideStandby();
    CHECK(drives[0].flushCount == 1 && drives[0].unloadCount == 0 && drives[0].standbyCount == 1);

    // Drives that can't do it are stopped, also if what they say isn't valid
    for (int i = 0; i < 3; i++) {
        static const uint16_t words[] = {0x4003, 0x2003, 0xFFFF};
        startWithUnload(words[i]);
        idePark();
        CHECK(drives[0].flushCount == 1 && drives[0].unloadCount == 0 && drives[0].standbyCount == 1);
    }

    // And if it fails or is refused
    startWithUnload(0x6003);
    drives[0].isUnloadFailing = true;
    idePark();
    CHECK(drives[0].unloadCount == 1 && drives[0].standbyCount == 1);
    startWithUnload(0x6003);
    drives[0].refusedCommand = IDE_CMD_IDLE_IMMEDIATE;
    idePark();
    CHECK(drives[0].unloadCount == 0 && drives[0].standbyCount == 1);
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
    CHECK(ideInfo[0].m_fDriveExists);
    CHECK(ideWriteSector(0, written, 0x0ABCDEF0, 1) == 0 && drives[0].lastSector == 0x0ABCDEF0);
}

static void testPasswords(void) {
    uint8_t password[32] = {0};

    startTest("IDE: passwords");
    start();
    BootIdeInit();
    CHECK(CalculateDrivePassword(0, password, (uint8_t*)&eeprom) == 0);
    CHECK(DriveSecurityChange(IDE_BASE1, 0, IDE_CMD_SECURITY_SET_PASSWORD, password) == 0);
    CHECK(ideInfo[0].m_securitySettings & 0x0002);
    CHECK(memcmp(drives[0].password, password, 32) == 0);
    CHECK(memcmp(drives[0].masterPassword, "TEAMASSEMBLY\0", 13) == 0);

    // After a power off
    drives[0].identify[128] |= 0x0004;
    BootIdeInit();
    CHECK((ideInfo[0].m_securitySettings & 0x0004) == 0);

    CHECK(HDD_SECURITY_SendATACommand(0, IDE_CMD_SECURITY_DISABLE, "WRONG", true) != 0);
    CHECK(ideInfo[0].m_securitySettings & 0x0002);
    CHECK(HDD_SECURITY_SendATACommand(0, IDE_CMD_SECURITY_DISABLE, "TEAMASSEMBLY", true) == 0);
    CHECK((ideInfo[0].m_securitySettings & 0x0002) == 0);

    // Locked with another EEPROM
    drives[0].identify[128] |= 0x0006;
    drives[0].password[0] ^= 1;
    BootIdeInit();
    CHECK(ideInfo[0].m_fDriveExists && (ideInfo[0].m_securitySettings & 0x0004));
}

static void testSMART(void) {
    startTest("IDE: S.M.A.R.T.");
    start();
    BootIdeInit();
    CHECK(driveSMARTRETURNSTATUS(0) == 0);
    drives[0].isFailing = true;
    CHECK(driveSMARTRETURNSTATUS(0) == 1);
    CHECK(driveToggleSMARTFeature(0, 0xD9) == false && ideInfo[0].m_fSMARTEnabled == false);
    CHECK(driveToggleSMARTFeature(0, 0xD8) == false && ideInfo[0].m_fSMARTEnabled);
    CHECK(driveSMARTReadData(0, 0xD0, readBack) && readBack[1] == 7 + 0xD0);
    drives[0].failingCommands = 1;
    CHECK(driveSMARTReadData(0, 0xD1, readBack) == false);
}

static void testDVD(void) {
    startTest("IDE: DVD drive");
    start();
    BootIdeInit();
    memcpy(getFakeSector(&drives[1], 0x12345), written, 2048);
    CHECK(ideReadSector(1, readBack, 0x12345, 0, 2048) == 0);
    CHECK(memcmp(readBack, written, 2048) == 0);
    CHECK(ideReadSector(1, readBack, 0x12345, 0, 512) != 0);

    drives[1].needsAttention = true; // Another disc
    CHECK(ideReadSector(1, readBack, 0x12345, 0, 2048) != 0);
    CHECK(ideReadSector(1, readBack, 0x12345, 0, 2048) == 0);
}

void testIde(void) {
    testDetection();
    testBrokenDVDDrive();
    testSectors();
    testStandby();
    testPark();
    testErrors();
    testPasswords();
    testSMART();
    testDVD();
}
