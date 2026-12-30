// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef _Xenium_H_
#define _Xenium_H_

#include "UserBank.h"
#include <stdbool.h>
#include <stdint.h>

// Xenium and OpenXenium modchips. The registers are described in the VHDL of OpenXenium.
// The 2MB of flash are always seen through one of the banks. The 256KB, 512KB and 1MB user banks share the same first MB.

#define XENIUM_BANK_COUNT 7
extern const UserBank xeniumBanks[XENIUM_BANK_COUNT];

// NULL if it's not one of the user banks
const UserBank*       getXeniumBank(FlashBank bank);

// Only looks at the ports, the flash chip has to be checked too.
bool                  Xenium_isDetected(void);

// Remember which bank we were started from. To call once, before selecting another one or using the flash chip.
void                  Xenium_init(void);

// The bank we were started from, or the one of the BIOS that was running before the XBE
FlashBank             Xenium_getStartBank(void);

// The main and recovery banks. Only XBlast OS can be flashed there.
bool                  Xenium_isSystemBank(FlashBank bank);

// Also true for FlashBank_OSBank if we were started from the recovery bank. PrometheOS and XeniumOS have their settings there, ours never go there.
bool                  Xenium_isRecoveryBank(FlashBank bank);

// Size of one of these, of a user bank or of the bank we were started from. 0 for the others.
uint32_t              Xenium_getBankSize(FlashBank bank);

// Make one of these banks readable.
void                  Xenium_selectBank(FlashBank bank);

// To call right before a reboot. All the TSOP banks are the same here: the modchip goes silent until a power cycle.
void                  Xenium_selectBootBank(FlashBank bank);

// True if XBlast OS was started from this bank, or from one that shares a part of it.
bool                  Xenium_isUsedByOS(FlashBank bank);

// False for the bank of XeniumOS, if it would overwrite XBlast OS, or if the bank isn't the one that is selected.
bool                  Xenium_canWrite(FlashBank bank);

// Only if XBlast OS was started from the main bank, or the one of XeniumOS
bool                  Xenium_canSaveSettings(void);

// Same colors as the front LED
void                  Xenium_setLED(uint8_t ledColor);

#endif // _Xenium_H_
