// SPDX-License-Identifier: GPL-2.0-or-later

// HMAC-SHA-1, as described in FIPS 198-1: a hash that can only be calculated with the key.
// It's a hash of the key and the data (the inner one), and then a hash of the key and that result (the outer one).
// The key fills a whole block in both of them, each time changed with another value.

#include "BootHddKey.h"
#include "sha1.h"
#include "string.h"

#define INNER_VALUE 0x36
#define OUTER_VALUE 0x5C

#define FIRST_VERSION 9 // Nothing uses this one

// Not the keys of the EEPROM themselves, but what the hashes are after the block with the key
typedef struct {
    uint32_t inner[SHA1HashSize / 4];
    uint32_t outer[SHA1HashSize / 4];
} HashesAfterKey;

// clang-format off
static const HashesAfterKey eepromKeys[] = {
    [9 - FIRST_VERSION] = {
        .inner = {0x85F9E51A, 0xE04613D2, 0x6D86A50C, 0x77C32E3C, 0x4BD717A4},
        .outer = {0x5D7A9C6B, 0xE1922BEB, 0xB82CCDBC, 0x3137AB34, 0x486B52B3},
    },
    [EEPROM_EncryptV1_0 - FIRST_VERSION] = {
        .inner = {0x72127625, 0x336472B9, 0xBE609BEA, 0xF55E226B, 0x99958DAC},
        .outer = {0x76441D41, 0x4DE82659, 0x2E8EF85E, 0xB256FACA, 0xC4FE2DE8},
    },
    [EEPROM_EncryptV1_1 - FIRST_VERSION] = {
        .inner = {0x39B06E79, 0xC9BD25E8, 0xDBC6B498, 0x40B4389D, 0x86BBD7ED},
        .outer = {0x9B49BED3, 0x84B430FC, 0x6B8749CD, 0xEBFE5FE5, 0xD96E7393},
    },
    [EEPROM_EncryptV1_6 - FIRST_VERSION] = {
        .inner = {0x8058763A, 0xF97D4E0E, 0x865A9762, 0x8A3D920D, 0x08995B2C},
        .outer = {0x01075307, 0xA2F1E037, 0x1186EEEA, 0x88DA9992, 0x168A5609},
    },
};
// clang-format on

static void startAfterKey(SHA1Context* context, const uint32_t* hashAfterKey) {
    SHA1Reset(context);
    for (int i = 0; i < SHA1HashSize / 4; i++) {
        context->hash[i] = hashAfterKey[i];
    }
    context->size = SHA1BlockSize;
}

void hashWithEEPROMKey(EEPROM_EncryptVersion version, const uint8_t* data, uint32_t size, uint8_t result[SHA1HashSize]) {
    const HashesAfterKey* key = &eepromKeys[version - FIRST_VERSION];
    SHA1Context           context;
    uint8_t               innerHash[SHA1HashSize];

    startAfterKey(&context, key->inner);
    SHA1Input(&context, data, size);
    SHA1Result(&context, innerHash);

    startAfterKey(&context, key->outer);
    SHA1Input(&context, innerHash, sizeof(innerHash));
    SHA1Result(&context, result);
}

static void startWithKey(SHA1Context* context, const uint8_t* key, uint32_t keySize, uint8_t value) {
    uint8_t block[SHA1BlockSize] = {0};

    memcpy(block, key, keySize);
    for (int i = 0; i < sizeof(block); i++) {
        block[i] ^= value;
    }
    SHA1Reset(context);
    SHA1Input(context, block, sizeof(block));
}

void hashWithKey(const uint8_t* key, uint32_t keySize, const uint8_t* first, uint32_t firstSize, const uint8_t* second, uint32_t secondSize,
                 uint8_t result[SHA1HashSize]) {
    SHA1Context context;
    uint8_t     innerHash[SHA1HashSize];

    startWithKey(&context, key, keySize, INNER_VALUE);
    SHA1Input(&context, first, firstSize);
    SHA1Input(&context, second, secondSize);
    SHA1Result(&context, innerHash);

    startWithKey(&context, key, keySize, OUTER_VALUE);
    SHA1Input(&context, innerHash, sizeof(innerHash));
    SHA1Result(&context, result);
}
