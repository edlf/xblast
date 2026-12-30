// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef _Modxo_H_
#define _Modxo_H_

#include "UserBank.h"
#include <stdbool.h>
#include <stdint.h>

// Modchips that run Modxo, from its source code (Team-Resurgent/Modxo on GitHub). The flash chip has:
// - 256KB: Modxo itself and its settings. Never written, the modchip would need a USB cable to work again.
// - 256KB: the main bank, which starts when the console is turned on
// - 512KB: PrometheOS, if it's used. The last 4KB have its settings.
// - 1MB to 4MB: the user banks, at the same place as in PrometheOS. A 2MB chip has the same 7 as a Xenium.

#define MODXO_BANK_COUNT  28 // The first 7 are the ones of the first MB, and so on
#define MODXO_SECTOR_SIZE (4 * 1024)
extern const UserBank modxoBanks[MODXO_BANK_COUNT];

// How many of them this flash chip has
int                   Modxo_getUserBankCount(void);

// NULL if it's not one of the user banks
const UserBank*       getModxoBank(FlashBank bank);

// Only looks at its ID
bool                  Modxo_isDetected(void);

// Remember which bank we were started from. To call once, before selecting another one. Returns false if the flash that we
// see isn't the one of the Modxo: the console was started from the TSOP.
bool                  Modxo_init(void);

// The bank we were started from, or the one of the BIOS that was running before the XBE. FlashBank_NoBank if it's another one.
FlashBank             Modxo_getStartBank(void);

// Size of a user bank, the main one or the one we were started from. 0 for the others.
uint32_t              Modxo_getBankSize(FlashBank bank);
uint32_t              Modxo_getFlashSize(void);

// Make one of these banks readable.
void                  Modxo_selectBank(FlashBank bank);

// Same, for the bank that has the settings of PrometheOS. It has no FlashBank, so that nothing else can be flashed there.
void                  Modxo_selectPrometheOS(void);

// To call right before a reboot. All the TSOP banks are the same here: the modchip goes silent until a power cycle.
void                  Modxo_selectBootBank(FlashBank bank);

// True if XBlast OS was started from this bank, or from one that shares a part of it.
bool                  Modxo_isUsedByOS(FlashBank bank);

// False if it would overwrite XBlast OS, or if the bank isn't the one that is selected.
bool                  Modxo_canWrite(FlashBank bank);

// Only if XBlast OS was started from the main bank
bool                  Modxo_canSaveSettings(void);

// The address is in the selected bank. These only start it, and do nothing out of the banks above. The flash can't be read
// until Modxo_isBusy() returns false.
void                  Modxo_eraseSector(uint32_t address);
void                  Modxo_writeSector(uint32_t address, const uint8_t data[MODXO_SECTOR_SIZE]); // Can only clear bits
bool                  Modxo_isBusy(void);

#endif // _Modxo_H_
