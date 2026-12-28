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

static __inline void IoOutputByte(unsigned short wAds, unsigned char bValue) {
    __asm__ __volatile__("outb %b0,%w1" : : "a"(bValue), "Nd"(wAds));
}

static __inline void IoOutputWord(unsigned short wAds, unsigned short wValue) {
    __asm__ __volatile__("outw %0,%w1" : : "a"(wValue), "Nd"(wAds));
}

static __inline void IoOutputDword(unsigned short wAds, unsigned int dwValue) {
    __asm__ __volatile__("outl %0,%w1" : : "a"(dwValue), "Nd"(wAds));
}


static __inline unsigned char IoInputByte(unsigned short wAds) {
    unsigned char _v;

    __asm__ __volatile__("inb %w1,%0" : "=a"(_v) : "Nd"(wAds));
    return _v;
}

static __inline unsigned short IoInputWord(unsigned short wAds) {
    unsigned short _v;

    __asm__ __volatile__("inw %w1,%0" : "=a"(_v) : "Nd"(wAds));
    return _v;
}

static __inline unsigned int IoInputDword(unsigned short wAds) {
    unsigned int _v;

    __asm__ __volatile__("inl %w1,%0" : "=a"(_v) : "Nd"(wAds));
    return _v;
}

#endif /* INCLUDE_IOPORTS_H_ */
