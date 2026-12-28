// SPDX-License-Identifier: GPL-2.0-or-later

// SHA-1, as described in FIPS 180-4. Also used by the boot loader and the PC tools.

#ifndef LIB_CRYPT_SHA1_H_
#define LIB_CRYPT_SHA1_H_

#include <stdint.h>

#define SHA1HashSize  20
#define SHA1BlockSize 64

typedef struct SHA1Context {
    uint64_t size; // Bytes added so far
    uint32_t hash[SHA1HashSize / 4];
    uint8_t  block[SHA1BlockSize]; // The last bytes, until there are enough for a whole block
} SHA1Context;

void SHA1Reset(SHA1Context* context);
void SHA1Input(SHA1Context* context, const uint8_t* data, uint32_t length);
void SHA1Result(SHA1Context* context, uint8_t result[SHA1HashSize]); // Needs a reset before it can be used again

#endif /* LIB_CRYPT_SHA1_H_ */
