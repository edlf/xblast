// SPDX-License-Identifier: Unlicense

// GCC 32/64-bit integer arithmetic support for 32-bit systems that can't link
// to libgcc.

#include <stdint.h>

// Only has what GCC calls in this firmware. If the linker misses another one, such as __divdi3 for signed divisions, get it
// from the original below.

// Function prototypes and descriptions are taken from
// https://gcc.gnu.org/onlinedocs/gccint/Integer-library-routines.html.

// This file may be #include'd by another file, so we try not to pollute the
// namespace and stdint.h is the only header we import.

// All functions must be resolvable by the linker and therefore can't be inline
// or static, even if they're #included into the file where they'll be used.

// For best performance we try to avoid branching. This makes the code a little
// weird in places.

// See https://github.com/glitchub/arith64 for more information.
// This software is released as-is into the public domain, as described at
// https://unlicense.org. Do whatever you like with it.

#define arith64_u64 uint64_t
#define arith64_s64 int64_t
#define arith64_u32 uint32_t

typedef union {
    arith64_u64 u64;
    arith64_s64 s64;
    struct
    {
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
        arith64_u32 hi;
        arith64_u32 lo;
#else
        arith64_u32 lo;
        arith64_u32 hi;
#endif
    } u32;
} arith64_word;

// extract hi and lo 32-bit words from 64-bit value
#define arith64_hi(n) (arith64_word){.u64 = n}.u32.hi
#define arith64_lo(n) (arith64_word){.u64 = n}.u32.lo

// Return the number of leading 0-bits in a, starting at the
// most significant bit position. If a is zero, the result is undefined.
int __clzdi2(arith64_u64 a) {
    int b, n = 0;
    b = !(a & 0xffffffff00000000ULL) << 5;
    n += b;
    a <<= b;
    b = !(a & 0xffff000000000000ULL) << 4;
    n += b;
    a <<= b;
    b = !(a & 0xff00000000000000ULL) << 3;
    n += b;
    a <<= b;
    b = !(a & 0xf000000000000000ULL) << 2;
    n += b;
    a <<= b;
    b = !(a & 0xc000000000000000ULL) << 1;
    n += b;
    a <<= b;
    return n + !(a & 0x8000000000000000ULL);
}

// Calculate both the quotient and remainder of the unsigned division of a by
// b. The return value is the quotient, and the remainder is placed in variable
// pointed to by c (if it's not NULL).
arith64_u64 __divmoddi4(arith64_u64 a, arith64_u64 b, arith64_u64* c) {
    if (b > a) // divisor > numerator?
    {
        if (c) {
            *c = a; // remainder = numerator
        }
        return 0; // quotient = 0
    }
    if (!arith64_hi(b)) // divisor is 32-bit
    {
        if (b == 0) // divide by 0
        {
            volatile char x = 0;
            x               = 1 / x; // force an exception
        }
        if (b == 1) // divide by 1
        {
            if (c) {
                *c = 0; // remainder = 0
            }
            return a; // quotient = numerator
        }
        if (!arith64_hi(a)) // numerator is also 32-bit
        {
            if (c) { // use generic 32-bit operators
                *c = arith64_lo(a) % arith64_lo(b);
            }
            return arith64_lo(a) / arith64_lo(b);
        }
    }

    // let's do long division
    char        bits = __clzdi2(b) - __clzdi2(a) + 1; // number of bits to iterate (a and b are non-zero)
    arith64_u64 rem  = a >> bits;                     // init remainder
    a <<= 64 - bits;                                  // shift numerator to the high bit
    arith64_u64 wrap = 0;                             // start with wrap = 0
    while (bits-- > 0)                                // for each bit
    {
        rem  = (rem << 1) | (a >> 63);             // shift numerator MSB to remainder LSB
        a    = (a << 1) | (wrap & 1);              // shift out the numerator, shift in wrap
        wrap = ((arith64_s64)(b - rem - 1) >> 63); // wrap = (b > rem) ? 0 : 0xffffffffffffffff (via sign extension)
        rem -= b & wrap;                           // if (wrap) rem -= b
    }
    if (c) {
        *c = rem; // maybe set remainder
    }
    return (a << 1) | (wrap & 1); // return the quotient
}

// Return the quotient of the unsigned division of a by b.
arith64_u64 __udivdi3(arith64_u64 a, arith64_u64 b) {
    return __divmoddi4(a, b, (void*)0);
}

// Return the remainder of the unsigned division of a by b.
arith64_u64 __umoddi3(arith64_u64 a, arith64_u64 b) {
    arith64_u64 r;
    __divmoddi4(a, b, &r);
    return r;
}

// GCC calls this one if it needs both the quotient and the remainder of unsigned numbers, which is what __divmoddi4 above
// calculates.
arith64_u64 __udivmoddi4(arith64_u64 a, arith64_u64 b, arith64_u64* c) {
    return __divmoddi4(a, b, c);
}
