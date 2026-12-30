// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef _HDDLOCKMENUACTIONS_H_
#define _HDDLOCKMENUACTIONS_H_

#include "BootEEPROM.h"
#include <stdbool.h>
#include <stdint.h>

// The menu entries that lock or unlock a drive
typedef struct {
    uint8_t driveId;
    char*   text;
    char*   networkText;
} LockEntries;

// Makes the texts say what the entries do now
void updateLockEntries(const LockEntries* entries);
void toggleHDDLock(void* lockEntries);
void toggleHDDLockFromNetwork(void* lockEntries);

// With the password that belongs to source, the EEPROM of a console. They return true if it worked.
// Interactive asks first and shows the result, otherwise only problems are shown.
bool LockHDD(int driveId, bool isInteractive, const EEPROMDATA* source);
bool UnlockHDD(int driveId, bool isInteractive, const EEPROMDATA* source);

void DisplayHDDPassword(void* drive);

#endif
