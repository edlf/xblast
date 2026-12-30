// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef _HDDMENUACTIONS_H_
#define _HDDMENUACTIONS_H_

#include <stdbool.h>
#include <stdint.h>

extern bool partitionsReplaced; // By FormatDriveFG() or WritePartitionTable()

#define F_GEQUAL 0x10
#define F137_G   0x20
#define F_NOG    0x40

typedef struct {
    uint8_t driveIndex;
    char*   string1; // Texts in the menu that change with the state of the drive
    char*   string2;
} LockUnlockCommonParams;

void AssertLockUnlock(void* customStructPtr);
void AssertLockUnlockFromNetwork(void* customStructPtr);
// With the password that belongs to that EEPROM. Verbose asks first and shows the result, otherwise only problems are
// shown. They return true if it worked.
bool LockHDD(int driveId, bool verbose, uint8_t* eepromPtr);
bool UnlockHDD(int driveId, bool verbose, uint8_t* eepromPtr);

void DisplayHDDPassword(void* customString);

void FormatCacheDrives(void* driveId);
void FormatDriveC(void* driveId);
void FormatDriveE(void* driveId);

void DisplayHDDInfo(void* driveId);
void DisplayPartitionInfo(void* driveId);
void TestHDDSpeed(void* driveId); // Asks before it writes anything

void FormatDriveFG(void* driveId);
void FormatExtendedDrive(void* driveId); // F: and the ones after it. The number of the partition is in the 4 high bits.
void WritePartitionTable(void* driveId); // Without formatting

void AssertSMARTEnableDisable(void* customString);
void ReadSMARTValues(void* customString);

#endif
