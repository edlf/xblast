// SPDX-License-Identifier: GPL-2.0-only

#ifndef _I386_BITOPS_H
#define _I386_BITOPS_H

#include <stdint.h>

/*
 * Copyright 1992, Linus Torvalds.
 *
 * bit 0 is the LSB of addr; bit 32 is the LSB of (addr+1).
 */

#define ADDR (*(volatile int32_t*)addr)

static __inline__ void set_bit(int nr, volatile void* addr) {
    __asm__ __volatile__("btsl %1,%0"
                         : "=m"(ADDR)
                         : "Ir"(nr));
}

static __inline__ void clear_bit(int nr, volatile void* addr) {
    __asm__ __volatile__("btrl %1,%0"
                         : "=m"(ADDR)
                         : "Ir"(nr));
}

/**
 * find_first_zero_bit - find the first zero bit in a memory region
 * @addr: The address to start the search at
 * @size: The maximum size to search
 *
 * Returns the bit-number of the first zero bit, not the number of the byte
 * containing a bit.
 */
static __inline__ int find_first_zero_bit(void* addr, uint32_t size) {
    int d0, d1, d2;
    int res;

    if (!size) {
        return 0;
    }
    /* This looks at memory. Mark it volatile to tell gcc not to move it around */
    __asm__ __volatile__(
        "movl $-1,%%eax\n\t"
        "xorl %%edx,%%edx\n\t"
        "repe; scasl\n\t"
        "je 1f\n\t"
        "xorl -4(%%edi),%%eax\n\t"
        "subl $4,%%edi\n\t"
        "bsfl %%eax,%%edx\n"
        "1:\tsubl %%ebx,%%edi\n\t"
        "shll $3,%%edi\n\t"
        "addl %%edi,%%edx"
        : "=d"(res), "=&c"(d0), "=&D"(d1), "=&a"(d2)
        : "1"((size + 31) >> 5), "2"(addr), "b"(addr));
    return res;
}

/**
 * find_next_zero_bit - find the first zero bit in a memory region
 * @addr: The address to base the search on
 * @offset: The bitnumber to start searching at
 * @size: The maximum size to search
 */
static __inline__ int find_next_zero_bit(void* addr, int size, int offset) {
    uint32_t* p   = ((uint32_t*)addr) + (offset >> 5);
    int       set = 0, bit = offset & 31, res;

    if (bit) {
        /*
         * Look for zero in first byte
         */
        __asm__("bsfl %1,%0\n\t"
                "jne 1f\n\t"
                "movl $32, %0\n"
                "1:"
                : "=r"(set)
                : "r"(~(*p >> bit)));
        if (set < (32 - bit)) {
            return set + offset;
        }
        set = 32 - bit;
        p++;
    }
    /*
     * No zero yet, search remaining full bytes for a zero
     */
    res = find_first_zero_bit(p, size - 32 * (p - (uint32_t*)addr));
    return (offset + set + res);
}

#endif /* _I386_BITOPS_H */
