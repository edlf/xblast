/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#ifndef _Xenium_H_
#define _Xenium_H_

#include "lpcmod_v1.h"
#include <stdbool.h>
#include <stdint.h>

// Xenium and OpenXenium modchips. The registers are described in the VHDL of OpenXenium.
// The 2MB of flash are always seen through one of the banks. The 256KB, 512KB and 1MB user banks share the same first MB.

typedef struct {
    FlashBank   bank;
    uint32_t    start; // In the flash chip
    uint32_t    size;
    const char* name;    // 20 characters max to properly display on LCD.
    const char* cfgName; // In xblast.cfg
} XeniumBank;

#define XENIUM_BANK_COUNT 7
extern const XeniumBank xeniumBanks[XENIUM_BANK_COUNT];

// NULL if it's not one of the user banks
const XeniumBank*       getXeniumBank(FlashBank bank);

// Only looks at the ports, the flash chip has to be checked too.
bool                    Xenium_isDetected(void);

// Remember which bank we were started from. To call once, before selecting another one.
void                    Xenium_init(void);

// Size of a user bank or of the bank we were started from. 0 for the others.
uint32_t                Xenium_getBankSize(FlashBank bank);

// Make a user bank, or the one we were started from, readable.
void                    Xenium_selectBank(FlashBank bank);

// PrometheOS and XeniumOS have their settings there. Only to read them, Xenium_canWrite() refuses this bank.
void                    Xenium_selectRecoveryBank(void);

// Back to the bank we were started from. Don't select another one directly: a console kept reading the recovery bank after that.
void                    Xenium_leaveRecoveryBank(void);

// To call right before a reboot. All the TSOP banks are the same here: the modchip goes silent until a power cycle.
void                    Xenium_selectBootBank(FlashBank bank);

// True if these user banks share a part of the flash, or are the same.
bool                    Xenium_isSharing(FlashBank bank, FlashBank otherBank);

// True if XBlast OS was started from this bank, or from one that shares a part of it.
bool                    Xenium_isUsedByOS(FlashBank bank);

// False for everything that isn't ours (XeniumOS, recovery...), if it would overwrite XBlast OS, or if the bank isn't the one that is selected.
bool                    Xenium_canWrite(FlashBank bank);

// False if XBlast OS was started from a user bank. Only the BIOS goes there.
bool                    Xenium_canSaveSettings(void);

// Same colors as the front LED
void                    Xenium_setLED(uint8_t ledColor);

#endif // _Xenium_H_
