// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef _ModchipBanks_H_
#define _ModchipBanks_H_

#include "lpcmod_v1.h"
#include <stdbool.h>
#include <stdint.h>

// What can be done with the flash banks, whichever modchip it is. BootLPCMod.h has the functions that switch to them.

// XBlast OS can select, flash and start the banks of this modchip.
bool        hasModchipBanks(void);

// The user bank that XBlast OS was started from. NULL if it's another kind of bank, or the XBE.
const char* getStartBankName(void);

// The one to boot, until the user picks another one
uint8_t     getDefaultBootBank(void);

// If it can be in the settings. The ones of another modchip can't be started.
bool        isBankOfThisModchip(uint8_t bank);

// 0 if it's the whole flash chip
uint32_t    getModchipBankSize(FlashBank bank);

// To check right before writing. The bank has to be selected.
bool        canWriteBank(FlashBank bank);

// Never the bank of XBlast OS, or the TSOP: the console needs one to start.
bool        canEraseBank(FlashBank bank);

// This bank was just flashed with a BIOS, or erased. Some modchips have a list to update.
void        updateBankList(FlashBank bank, bool hasBIOS);

// Why the last update of this list has failed. NULL if it hasn't.
const char* getBankListProblem(void);

#endif // _ModchipBanks_H_
