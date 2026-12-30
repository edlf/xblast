// SPDX-License-Identifier: GPL-2.0-or-later

/***************************************************************************
      Includes used by XBox boot code
 ***************************************************************************/

#pragma once

#include "drivers/pci/i2c.h"
#include "ioports.h"
#include <stddef.h>
#include <stdint.h>

/* ----------------------------  Memory  ----------------------------------------------------------- */

#define LOADER_START  0x00100000 // RAM_CODE in bootrom.ld
#define COMPRESSED_OS 0x02000000 // A copy of the one in flash

#define NV_PCRTC_START (*(volatile uint32_t*)0xFD600800) // RAM address of the picture

// XBlast OS, at CODE_LOC_START
static inline void __attribute__((noreturn)) startOS(void) {
    __asm__ __volatile__("cld\n"
                         "ljmp $0x10, $0x03800000\n");
    __builtin_unreachable();
}

////////// 2bBootStartBios.c

void  BootStartBiosLoader(void) __attribute__((noreturn));

///////// 2bPicResponseAction.c has its own I2CTransmitWord(), see smc.h

///////// 2bBootLibrary.c

void* memcpy(void* __restrict __dest, const void* __restrict __src, size_t __n);
void* memset(void* __s, int __c, size_t __n);
int   memcmp(const void* pb, const void* pb1, size_t n);
