/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#ifndef INCLUDE_IOPORTS_H_
#define INCLUDE_IOPORTS_H_

#include <stdint.h>

static __inline void IoOutputByte(uint16_t wAds, uint8_t bValue) {
    __asm__ __volatile__("outb %b0,%w1" : : "a"(bValue), "Nd"(wAds));
}

static __inline void IoOutputWord(uint16_t wAds, uint16_t wValue) {
    __asm__ __volatile__("outw %0,%w1" : : "a"(wValue), "Nd"(wAds));
}

static __inline void IoOutputDword(uint16_t wAds, uint32_t dwValue) {
    __asm__ __volatile__("outl %0,%w1" : : "a"(dwValue), "Nd"(wAds));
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

#endif /* INCLUDE_IOPORTS_H_ */
