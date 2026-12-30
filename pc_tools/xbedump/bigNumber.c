// SPDX-License-Identifier: GPL-2.0-or-later

#include "bigNumber.h"
#include <stdbool.h>
#include <string.h>

static void setNumber(BigNumber* number, uint32_t value) {
    memset(number, 0, sizeof(*number));
    number->words[0] = value;
}

void numberFromBytes(BigNumber* number, const unsigned char* bytes, int size) {
    setNumber(number, 0);
    for (int i = 0; i < size; i++) {
        number->words[i / 4] |= (uint32_t)bytes[i] << (i % 4 * 8);
    }
}

void numberToBytes(unsigned char* bytes, const BigNumber* number) {
    for (int i = 0; i < NUMBER_BYTES; i++) {
        bytes[i] = (unsigned char)(number->words[i / 4] >> (i % 4 * 8));
    }
}

static bool getBit(const BigNumber* number, int bit) {
    return (number->words[bit / 32] >> (bit % 32)) & 1;
}

static bool isSmaller(const BigNumber* a, const BigNumber* b) {
    for (int i = NUMBER_WORDS - 1; i >= 0; i--) {
        if (a->words[i] != b->words[i]) {
            return a->words[i] < b->words[i];
        }
    }
    return false;
}

static void add(BigNumber* number, const BigNumber* other) {
    uint64_t sum = 0;

    for (int i = 0; i < NUMBER_WORDS; i++) {
        sum += (uint64_t)number->words[i] + other->words[i];
        number->words[i] = (uint32_t)sum;
        sum >>= 32; // Carry
    }
}

static void subtract(BigNumber* number, const BigNumber* other) {
    uint32_t borrow = 0;

    for (int i = 0; i < NUMBER_WORDS; i++) {
        const uint64_t difference = (uint64_t)number->words[i] - other->words[i] - borrow;
        number->words[i]          = (uint32_t)difference;
        borrow                    = (uint32_t)(difference >> 32) & 1;
    }
}

// number * factor + summand
static void multiplySmall(BigNumber* number, uint32_t factor, uint32_t summand) {
    uint64_t carry = summand;

    for (int i = 0; i < NUMBER_WORDS; i++) {
        carry += (uint64_t)number->words[i] * factor;
        number->words[i] = (uint32_t)carry;
        carry >>= 32;
    }
}

// Returns the remainder
static uint32_t divideSmall(BigNumber* number, uint32_t divisor) {
    uint64_t remainder = 0;

    for (int i = NUMBER_WORDS - 1; i >= 0; i--) {
        remainder        = remainder << 32 | number->words[i];
        number->words[i] = (uint32_t)(remainder / divisor);
        remainder %= divisor;
    }
    return (uint32_t)remainder;
}

// a * b, remainder of the division by modulus. a has to be smaller than the modulus.
// Like multiplying on paper, but with binary digits: double the result, add "a" if the next digit of "b" is 1.
static void multiplyModulo(BigNumber* result, const BigNumber* a, const BigNumber* b, const BigNumber* modulus) {
    BigNumber product;

    setNumber(&product, 0);
    for (int bit = NUMBER_BYTES * 8 - 1; bit >= 0; bit--) {
        add(&product, &product);
        if (!isSmaller(&product, modulus)) {
            subtract(&product, modulus);
        }

        if (getBit(b, bit)) {
            add(&product, a);
            if (!isSmaller(&product, modulus)) {
                subtract(&product, modulus);
            }
        }
    }
    *result = product;
}

void powerModulo(BigNumber* result, const BigNumber* base, const BigNumber* exponent, const BigNumber* modulus) {
    BigNumber power, factor;
    int       bits = NUMBER_BYTES * 8;

    while (bits > 0 && !getBit(exponent, bits - 1)) {
        bits--;
    }

    setNumber(&power, 1);
    multiplyModulo(&factor, &power, base, modulus); // Makes it smaller than the modulus

    // The factor is base ^ 1, base ^ 2, base ^ 4, base ^ 8...
    for (int bit = 0; bit < bits; bit++) {
        if (getBit(exponent, bit)) {
            multiplyModulo(&power, &power, &factor, modulus);
        }
        multiplyModulo(&factor, &factor, &factor, modulus);
    }
    *result = power;
}

// With modulus = 3 * prime, the private key is the number that fits
//   private key * exponent = 1 + rounds * phi          phi = (3 - 1) * (prime - 1)
// for the first number of rounds that makes the right side divisible by the exponent.
void makeHabibiPrivateKey(BigNumber* privateKey, const BigNumber* exponent, const BigNumber* modulus) {
    const uint32_t divisor = exponent->words[0]; // Small enough for a single word
    BigNumber      phi     = *modulus, one, copy;

    setNumber(&one, 1);
    divideSmall(&phi, 3);
    subtract(&phi, &one);
    multiplySmall(&phi, 2, 0);

    copy                        = phi;
    const uint32_t phiRemainder = divideSmall(&copy, divisor);
    uint32_t       rounds       = 1;
    while (rounds < divisor && ((uint64_t)rounds * phiRemainder + 1) % divisor != 0) {
        rounds++;
    }

    *privateKey = phi;
    multiplySmall(privateKey, rounds, 1);
    divideSmall(privateKey, divisor);
}
