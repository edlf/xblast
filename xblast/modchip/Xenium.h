// SPDX-License-Identifier: GPL-2.0-or-later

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

// Remember which bank we were started from. To call once, before selecting another one or using the flash chip.
void                    Xenium_init(void);

// The user bank we were started from. NULL if it was another bank, or the XBE.
const XeniumBank*       Xenium_getUserBank(void);

// The main and recovery banks. Only XBlast OS can be flashed there.
bool                    Xenium_isSystemBank(FlashBank bank);

// Also true for FlashBank_OSBank if we were started from the recovery bank. PrometheOS and XeniumOS have their settings there, ours never go there.
bool                    Xenium_isRecoveryBank(FlashBank bank);

// Of a user, main or recovery bank, also when it's the one we were started from
const char*             Xenium_getBankName(FlashBank bank);

// Size of one of these, of a user bank or of the bank we were started from. 0 for the others.
uint32_t                Xenium_getBankSize(FlashBank bank);

// Make one of these banks readable.
void                    Xenium_selectBank(FlashBank bank);

// To call right before a reboot. All the TSOP banks are the same here: the modchip goes silent until a power cycle.
void                    Xenium_selectBootBank(FlashBank bank);

// True if these user banks share a part of the flash, or are the same.
bool                    Xenium_isSharing(FlashBank bank, FlashBank otherBank);

// True if XBlast OS was started from this bank, or from one that shares a part of it.
bool                    Xenium_isUsedByOS(FlashBank bank);

// False for the bank of XeniumOS, if it would overwrite XBlast OS, or if the bank isn't the one that is selected.
bool                    Xenium_canWrite(FlashBank bank);

// Only if XBlast OS was started from the main bank, or the one of XeniumOS
bool                    Xenium_canSaveSettings(void);

// Same colors as the front LED
void                    Xenium_setLED(uint8_t ledColor);

#endif // _Xenium_H_
