// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef _XeniumBanks_H_
#define _XeniumBanks_H_

#include "Xenium.h"

// Finds out how the user banks are used. The modchip doesn't know, but:
// - PrometheOS saves the bank and the name of each BIOS it flashes. When this list is there, only what it has is reported.
//   It's updated with what we flash and erase.
// - XeniumOS has a list too. The user can change it, so it's only used for the names, and never written.
// - Without the list of PrometheOS, the content of the banks is checked. A BIOS has a startup table at its start, so the banks without one are a part of a bigger BIOS.
// When there is no way to tell, all the possible banks are reported.

// Takes a while without the list of PrometheOS. Goes back to the bank we were started from. Only done once, at startup.
void        XeniumBanks_scan(void);

// This bank was just flashed with a BIOS that fills it, or erased. Also saves it in the list of PrometheOS,
// and then goes back to the bank we were started from.
void        XeniumBanks_setContent(FlashBank bank, bool hasBIOS);

// For the BIOS that is about to be flashed. The extension is removed. NULL if there is no file.
void        XeniumBanks_setNextName(const char* fileName);

// If the list of PrometheOS couldn't be updated by the last XeniumBanks_setContent()
bool        XeniumBanks_isSaveFailed(void);
const char* XeniumBanks_getSaveProblem(void); // Why, only if it has failed

// If this bank seems to have a complete BIOS. The ones that XBlast OS runs from are never reported.
bool        XeniumBanks_hasBIOS(FlashBank bank);

// If this bank goes in the boot menu. Same thing, but trusts the user for the one that the power button boots, unless it can't start.
bool        XeniumBanks_isInMenu(FlashBank bank);

// The name given in PrometheOS or XeniumOS, NULL if there is none.
const char* XeniumBanks_getName(FlashBank bank);

#ifdef DEV_FEATURES
// Why each bank is in the boot menu or not, and what is in flash now
void XeniumBanks_print(void);
#endif

#endif // _XeniumBanks_H_
