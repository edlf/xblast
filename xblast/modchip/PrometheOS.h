// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef _PrometheOS_H_
#define _PrometheOS_H_

#include <stdbool.h>

// The list of banks that PrometheOS saves in its settings, on a Xenium or a Modxo. For UserBanks.c.

typedef enum {
    PrometheOSList_None,
    PrometheOSList_Damaged, // It's there, but with a wrong checksum. Or reading the flash went wrong.
    PrometheOSList_Unknown, // From a newer version. Only its names are used.
    PrometheOSList_Trusted  // Only what it has is reported, and it's updated
} PrometheOSList;

// If there is a list, replaces the one of UserBanks.c with it. Goes back to the bank we were started from.
PrometheOSList PrometheOS_readList(void);

// This bank was just flashed or erased. bank is its position in getUserBank(), never the last one of a Xenium.
bool           PrometheOS_saveList(int bank, bool hasBIOS);

const char*    PrometheOS_getSaveProblem(void); // Why, only if it has failed

#endif // _PrometheOS_H_
