// SPDX-License-Identifier: GPL-2.0-or-later

// The calculations with 2048-bit numbers that the RSA signature of an XBE needs

#ifndef XBEDUMP_BIGNUMBER_H_
#define XBEDUMP_BIGNUMBER_H_

#include <stdint.h>

#define NUMBER_BYTES 256
#define NUMBER_WORDS (NUMBER_BYTES / 4 + 1) // One more, for results that are a bit larger before the remainder is taken

typedef struct {
    uint32_t words[NUMBER_WORDS]; // Lowest first
} BigNumber;

// The bytes are in the order of the XBE file, lowest first
void numberFromBytes(BigNumber* number, const unsigned char* bytes, int size);
void numberToBytes(unsigned char* bytes, const BigNumber* number); // NUMBER_BYTES bytes

// base ^ exponent, remainder of the division by modulus
void powerModulo(BigNumber* result, const BigNumber* base, const BigNumber* exponent, const BigNumber* modulus);

// The private key for a modulus that is 3 times a prime number, like the one of Habibi
void makeHabibiPrivateKey(BigNumber* privateKey, const BigNumber* exponent, const BigNumber* modulus);

#endif /* XBEDUMP_BIGNUMBER_H_ */
