/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#ifndef _XeniumBanks_H_
#define _XeniumBanks_H_

#include "Xenium.h"

// Finds out how the user banks are used. The modchip doesn't know, but:
// - PrometheOS and XeniumOS save the bank and the name of each BIOS they flash. This is only read, never changed.
// - A BIOS has a startup table at its start, so the banks without one are a part of a bigger BIOS.
// When there is no way to tell, all the possible banks are reported.

// Takes a while, and goes back to the bank we were started from. Only done once, at startup.
void        XeniumBanks_scan(void);

// This bank was just flashed with a BIOS that fills it, or erased. Nothing is read.
void        XeniumBanks_setContent(FlashBank bank, bool hasBIOS);

// If this bank seems to have a complete BIOS. The ones that XBlast OS runs from are never reported.
bool        XeniumBanks_hasBIOS(FlashBank bank);

// If this bank goes in the boot menu. Same thing, but trusts the user for the one that the power button boots, unless it can't start.
bool        XeniumBanks_isInMenu(FlashBank bank);

// The name given in PrometheOS or XeniumOS, NULL if there is none.
const char *XeniumBanks_getName(FlashBank bank);

#ifdef DEV_FEATURES
// Why each bank is in the boot menu or not, and what is in flash now
void XeniumBanks_print(void);
#endif

#endif // _XeniumBanks_H_
