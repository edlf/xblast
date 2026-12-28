// SPDX-License-Identifier: GPL-2.0-or-later

#include "sha1.h"

#define ROUNDS 80

static uint32_t rotateLeft(uint32_t value, int bits) {
    return value << bits | value >> (32 - bits);
}

static void hashBlock(uint32_t* hash, const uint8_t* block) {
    uint32_t words[ROUNDS];
    uint32_t a = hash[0], b = hash[1], c = hash[2], d = hash[3], e = hash[4];

    for (int i = 0; i < 16; i++) {
        words[i] = (uint32_t)block[i * 4] << 24 | block[i * 4 + 1] << 16 | block[i * 4 + 2] << 8 | block[i * 4 + 3];
    }
    for (int i = 16; i < ROUNDS; i++) {
        words[i] = rotateLeft(words[i - 3] ^ words[i - 8] ^ words[i - 14] ^ words[i - 16], 1);
    }

    for (int i = 0; i < ROUNDS; i++) {
        uint32_t mixed;

        if (i < 20) {
            mixed = ((b & c) | (~b & d)) + 0x5A827999;
        } else if (i < 40) {
            mixed = (b ^ c ^ d) + 0x6ED9EBA1;
        } else if (i < 60) {
            mixed = ((b & c) | (b & d) | (c & d)) + 0x8F1BBCDC;
        } else {
            mixed = (b ^ c ^ d) + 0xCA62C1D6;
        }
        mixed += rotateLeft(a, 5) + e + words[i];

        e = d;
        d = c;
        c = rotateLeft(b, 30);
        b = a;
        a = mixed;
    }

    hash[0] += a;
    hash[1] += b;
    hash[2] += c;
    hash[3] += d;
    hash[4] += e;
}

void SHA1Reset(SHA1Context* context) {
    context->size    = 0;
    context->hash[0] = 0x67452301;
    context->hash[1] = 0xEFCDAB89;
    context->hash[2] = 0x98BADCFE;
    context->hash[3] = 0x10325476;
    context->hash[4] = 0xC3D2E1F0;
}

static void addByte(SHA1Context* context, uint8_t byte) {
    context->block[context->size % SHA1BlockSize] = byte;
    context->size++;
    if (context->size % SHA1BlockSize == 0) {
        hashBlock(context->hash, context->block);
    }
}

void SHA1Input(SHA1Context* context, const uint8_t* data, uint32_t length) {
    for (uint32_t i = 0; i < length; i++) {
        addByte(context, data[i]);
    }
}

void SHA1Result(SHA1Context* context, uint8_t result[SHA1HashSize]) {
    const uint64_t bits = context->size * 8;

    // The data ends with a 1 bit, and zeros until only the size still fits in the block
    addByte(context, 0x80);
    while (context->size % SHA1BlockSize != SHA1BlockSize - sizeof(bits)) {
        addByte(context, 0);
    }
    for (int shift = 56; shift >= 0; shift -= 8) {
        addByte(context, (uint8_t)(bits >> shift));
    }

    for (int i = 0; i < SHA1HashSize; i++) {
        result[i] = (uint8_t)(context->hash[i / 4] >> (24 - i % 4 * 8));
    }
}
