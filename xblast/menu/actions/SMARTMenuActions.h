// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef _SMARTMENUACTIONS_H_
#define _SMARTMENUACTIONS_H_

#include <stdint.h>

// The menu entry that turns S.M.A.R.T. on or off
typedef struct {
    uint8_t driveId;
    char*   text;
} SMARTEntry;

// Makes the text say what the entry does now
void updateSMARTEntry(const SMARTEntry* entry);
void toggleSMART(void* smartEntry);
void ReadSMARTValues(void* drive);

#endif
