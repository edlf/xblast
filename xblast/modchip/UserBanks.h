// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef _UserBanks_H_
#define _UserBanks_H_

#include "UserBank.h"
#include <stdbool.h>

// Finds out how the user banks of a Xenium or a Modxo are used. The modchip doesn't know, but:
// - PrometheOS saves the bank and the name of each BIOS it flashes. When this list is there, only what it has is reported.
//   It's updated with what we flash and erase.
// - XeniumOS has a list too. The user can change it, so it's only used for the names, and never written.
// - Without the list of PrometheOS, the content of the banks is checked. A BIOS has a startup table at its start, so the banks without one are a part of a bigger BIOS.
// When there is no way to tell, all the possible banks are reported.
// PrometheOS and XeniumOS don't have the last bank of a Xenium in their lists. Its content is always checked, and it needs a startup
// table: what's left of XeniumOS is there.

#define USER_BANKS_PER_MB   7
#define USER_BANK_COUNT_MAX 28
#define USER_BANK_NAME_SIZE 20 // As the bank names of the other modchips
#define NEXT_NAME_SIZE      39 // The longest that PrometheOS saves

// Takes a while without the list of PrometheOS. Goes back to the bank we were started from. Only done once, at startup.
void        UserBanks_scan(void);

// This bank was just flashed with a BIOS that fills it, or erased. Also saves it in the list of PrometheOS,
// and then goes back to the bank we were started from.
void        UserBanks_setContent(FlashBank bank, bool hasBIOS);

// For the BIOS that is about to be flashed. NULL if it has none. What the lists can't have becomes "_", and it's cut if it's too long.
void        UserBanks_setNextName(const char* name);
void        UserBanks_setNextNameFromFile(const char* fileName); // Without the extension
const char* UserBanks_getNextName(void);

// If there is a list of PrometheOS, but the last UserBanks_setContent() couldn't update it
bool        UserBanks_isSaveFailed(void);

// If this bank seems to have a complete BIOS. The ones that XBlast OS runs from are never reported.
bool        UserBanks_hasBIOS(FlashBank bank);

// If this bank goes in the boot menu. Same thing, but trusts the user for the one that the power button boots, unless it can't start.
// The ones with XBlast OS are always there, also the one it runs from, or if the list of PrometheOS doesn't have them.
bool        UserBanks_isInMenu(FlashBank bank);

// The name given in PrometheOS or XeniumOS. Without one, it's NULL, except for XBlast OS.
const char* UserBanks_getName(FlashBank bank);

// For what reads these lists. A bank is its position in getUserBank(), -1 if there is none.
int         UserBanks_find(uint32_t start, uint32_t size);
void        UserBanks_addToList(int bank, const char* name); // Ignored if it's already in there
void        UserBanks_clearList(void);

#ifdef DEV_FEATURES
// Why each bank is in the boot menu or not, and what is in flash now
void UserBanks_print(void);
#endif

#endif // _UserBanks_H_
