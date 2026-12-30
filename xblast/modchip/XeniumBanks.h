// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef _XeniumBanks_H_
#define _XeniumBanks_H_

#include "Xenium.h"

// The lists of banks that PrometheOS and XeniumOS save in the recovery bank, for UserBanks.c

// Calls UserBanks_addToList() for each bank, and goes back to the bank we were started from. Returns true if it's the list
// of PrometheOS: only what it has is reported then, and it's updated.
bool        XeniumBanks_readList(void);

// This bank was just flashed or erased. bank is its position in xeniumBanks.
bool        XeniumBanks_saveList(int bank, bool hasBIOS);

const char* XeniumBanks_getSaveProblem(void); // Why, only if it has failed

#endif // _XeniumBanks_H_
