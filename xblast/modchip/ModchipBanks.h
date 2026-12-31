// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef _ModchipBanks_H_
#define _ModchipBanks_H_

#include "UserBank.h"
#include <stdbool.h>
#include <stdint.h>

// What can be done with the flash banks, whichever modchip it is. ModchipControl.h has the functions that switch to them, and
// UserBanks.h knows what is in them.

// XBlast OS can select, flash and start the banks of this modchip.
bool            hasModchipBanks(void);

// Only a Xenium and a Modxo have the ones of UserBank.h, and some more where only XBlast OS can be flashed.
bool            hasUserBanks(void);

// The user banks of this modchip
int             getUserBankCount(void);
const UserBank* getUserBank(int index);

// If it's one of them. Never true for a modchip without user banks.
bool            isUserBank(FlashBank bank);

// Also the ones of another modchip. NULL if it isn't a user bank.
const UserBank* findUserBank(FlashBank bank);
const UserBank* findUserBankByCFGName(const char* name);

// True if these user banks share a part of the flash, or are the same.
bool            isSharingFlash(FlashBank bank, FlashBank otherBank);

// True if XBlast OS was started from this bank, or from one that shares a part of it.
bool            isUsedByOS(FlashBank bank);

// The user bank that XBlast OS was started from. NULL if it's another kind of bank, or the XBE.
const UserBank* getStartUserBank(void);

// The main and recovery banks. The console starts from them.
bool            isSystemBank(FlashBank bank);

// Of a user, main or recovery bank, also when it's FlashBank_OSBank. Only if hasUserBanks() is true.
const char*     getModchipBankName(FlashBank bank);

// The one to boot, until the user picks another one
uint8_t         getDefaultBootBank(void);

// If it can be in the settings. The ones of another modchip can't be started.
bool            isBankOfThisModchip(uint8_t bank);

// 0 if it's the whole flash chip
uint32_t        getModchipBankSize(FlashBank bank);

// To check right before writing. The bank has to be selected.
bool            canWriteBank(FlashBank bank);

// Never the bank of XBlast OS, or the TSOP: the console needs one to start.
bool            canEraseBank(FlashBank bank);

// This bank was just flashed with a BIOS, or erased. Some modchips have a list to update.
void            updateBankList(FlashBank bank, bool hasBIOS);

// Why the last update of this list has failed. NULL if it hasn't.
const char*     getBankListProblem(void);

#endif // _ModchipBanks_H_
