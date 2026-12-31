// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef _HDDSPEEDTEST_H_
#define _HDDSPEEDTEST_H_

#include <stdbool.h>

bool isTestingWrites(void);     // The power has to stay on until the old data is back
void TestHDDSpeed(void* drive); // Asks before it writes anything

#endif
