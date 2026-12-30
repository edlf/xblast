// SPDX-License-Identifier: GPL-2.0-or-later

/***************************************************************************
      Includes used by XBox boot code
 ***************************************************************************/

#pragma once

#include <stddef.h>
#include <stdint.h>

///////////////////////////////
/* BIOS-wide error codes        all have b31 set  */

enum {
    ERR_SUCCESS           = 0, // completed without error

    ERR_I2C_ERROR_TIMEOUT = 0x80000001, // I2C action failed because it did not complete in a reasonable time
    ERR_I2C_ERROR_BUS     = 0x80000002, // I2C action failed due to non retryable bus error
};


/* ----------------------------  IO primitives -----------------------------------------------------------
 */

static __inline void IoOutputByte(uint16_t wAds, uint8_t bValue) {
    __asm__ __volatile__("outb %b0,%w1" : : "a"(bValue), "Nd"(wAds));
}

static __inline void IoOutputWord(uint16_t wAds, uint16_t wValue) {
    __asm__ __volatile__("outw %0,%w1" : : "a"(wValue), "Nd"(wAds));
}

static __inline uint8_t IoInputByte(uint16_t wAds) {
    uint8_t _v;
    __asm__ __volatile__("inb %w1,%0" : "=a"(_v) : "Nd"(wAds));
    return _v;
}

static __inline uint16_t IoInputWord(uint16_t wAds) {
    uint16_t _v;
    __asm__ __volatile__("inw %w1,%0" : "=a"(_v) : "Nd"(wAds));
    return _v;
}

static __inline uint32_t IoInputDword(uint16_t wAds) {
    uint32_t _v;
    __asm__ __volatile__("inl %w1,%0" : "=a"(_v) : "Nd"(wAds));
    return _v;
}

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

///////// 2bPicResponseAction.c

int   I2CTransmitWord(const uint8_t address, const uint16_t registerAndValue);

///////// 2bBootLibrary.c

void* memcpy(void* __restrict __dest, const void* __restrict __src, size_t __n);
void* memset(void* __s, int __c, size_t __n);
int   memcmp(const void* pb, const void* pb1, size_t n);
