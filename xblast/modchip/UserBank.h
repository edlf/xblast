// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef _UserBank_H_
#define _UserBank_H_

#include "ModchipRegisters.h"
#include <stdint.h>

// One of the many banks of a Xenium or a Modxo, for the BIOS of the user. The 256KB, 512KB and 1MB ones share the same flash.
typedef struct {
    FlashBank   bank;
    uint32_t    start; // In the flash chip
    uint32_t    size;
    const char* name;     // 20 characters max to properly display on LCD.
    const char* cfgName;  // In xblast.cfg and in scripts
    const char* dumpName; // In the name of a file
} UserBank;

#endif // _UserBank_H_
