// SPDX-License-Identifier: GPL-2.0-or-later

#include "signature.h"
#include "bigNumber.h"
#include "sha1.h"
#include <stdio.h>
#include <string.h>

#define HASH_LENGTH   20
#define SIGNED_START  0x104 // Everything in the headers after the signature
#define MODULUS_WORDS (NUMBER_BYTES / 4)

// What comes after the hash in a decrypted signature: 0, a lot of 0xFF, 1, 0
#define LAST_BYTE (NUMBER_BYTES - 1)

// clang-format off
static const uint8_t microsoftModulus[NUMBER_BYTES] = {
    0xd3, 0xd7, 0x4e, 0xe5, 0x66, 0x3d, 0xd7, 0xe6, 0xc2, 0xd4, 0xa3, 0xa1, 0xf2, 0x17, 0x36, 0xd4,
    0x2e, 0x52, 0xf6, 0xd2, 0x02, 0x10, 0xf5, 0x64, 0x9c, 0x34, 0x7b, 0xff, 0xef, 0x7f, 0xc2, 0xee,
    0xbd, 0x05, 0x8b, 0xde, 0x79, 0xb4, 0x77, 0x8e, 0x5b, 0x8c, 0x14, 0x99, 0xe3, 0xae, 0xc6, 0x73,
    0x72, 0x73, 0xb5, 0xfb, 0x01, 0x5b, 0x58, 0x46, 0x6d, 0xfc, 0x8a, 0xd6, 0x95, 0xda, 0xed, 0x1b,
    0x2e, 0x2f, 0xa2, 0x29, 0xe1, 0x3f, 0xf1, 0xb9, 0x5b, 0x64, 0x51, 0x2e, 0xa2, 0xc0, 0xf7, 0xba,
    0xb3, 0x3e, 0x8a, 0x75, 0xff, 0x06, 0x92, 0x5c, 0x07, 0x26, 0x75, 0x79, 0x10, 0x5d, 0x47, 0xbe,
    0xd1, 0x6a, 0x52, 0x90, 0x0b, 0xae, 0x6a, 0x0b, 0x33, 0x44, 0x93, 0x5e, 0xf9, 0x9d, 0xfb, 0x15,
    0xd9, 0xa4, 0x1c, 0xcf, 0x6f, 0xe4, 0x71, 0x94, 0xbe, 0x13, 0x00, 0xa8, 0x52, 0xca, 0x07, 0xbd,
    0x27, 0x98, 0x01, 0xa1, 0x9e, 0x4f, 0xa3, 0xed, 0x9f, 0xa0, 0xaa, 0x73, 0xc4, 0x71, 0xf3, 0xe9,
    0x4e, 0x72, 0x42, 0x9c, 0xf0, 0x39, 0xce, 0xbe, 0x03, 0x76, 0xfa, 0x2b, 0x89, 0x14, 0x9a, 0x81,
    0x16, 0xc1, 0x80, 0x8c, 0x3e, 0x6b, 0xaa, 0x05, 0xec, 0x67, 0x5a, 0xcf, 0xa5, 0x70, 0xbd, 0x60,
    0x0c, 0xe8, 0x37, 0x9d, 0xeb, 0xf4, 0x52, 0xea, 0x4e, 0x60, 0x9f, 0xe4, 0x69, 0xcf, 0x52, 0xdb,
    0x68, 0xf5, 0x11, 0xcb, 0x57, 0x8f, 0x9d, 0xa1, 0x38, 0x0a, 0x0c, 0x47, 0x1b, 0xb4, 0x6c, 0x5a,
    0x53, 0x6e, 0x26, 0x98, 0xf1, 0x88, 0xae, 0x7c, 0x96, 0xbc, 0xf6, 0xbf, 0xb0, 0x47, 0x9a, 0x8d,
    0xe4, 0xb3, 0xe2, 0x98, 0x85, 0x61, 0xb1, 0xca, 0x5f, 0xf7, 0x98, 0x51, 0x2d, 0x83, 0x81, 0x76,
    0x0c, 0x88, 0xba, 0xd4, 0xc2, 0xd5, 0x3c, 0x14, 0xc7, 0x72, 0xda, 0x7e, 0xbd, 0x1b, 0x4b, 0xa4,
};
// clang-format on

typedef struct {
    uint32_t exponent;
    uint8_t  modulus[NUMBER_BYTES]; // Lowest byte first
    uint8_t  privateKey[NUMBER_BYTES];
} RSAKey;

static RSAKey key; // The one that is used

// Keys

// Other last bytes make it a multiple of 3. That's how the private key could be found.
static void   makeHabibiKey(void) {
    static const uint8_t lastBytes[] = {0x6b, 0x90, 0x9c, 0x89};
    BigNumber            modulus, exponent, privateKey;

    memcpy(&key.modulus[NUMBER_BYTES - sizeof(lastBytes)], lastBytes, sizeof(lastBytes));
    numberFromBytes(&modulus, key.modulus, NUMBER_BYTES);
    numberFromBytes(&exponent, (const uint8_t*)&key.exponent, sizeof(key.exponent));
    makeHabibiPrivateKey(&privateKey, &exponent, &modulus);
    numberToBytes(key.privateKey, &privateKey);
}

void selectKey(KeyType type) {
    memset(&key, 0, sizeof(key));
    memcpy(key.modulus, microsoftModulus, NUMBER_BYTES);
    key.exponent = 65537;

    if (type == Key_Test) {
        printf("Using Linux Test Keys \n");
        key.exponent      = 1; // Nothing is encrypted
        key.privateKey[0] = 1;
    } else if (type == Key_Habibi) {
        makeHabibiKey();
        printf("Using Habibi Keys \n");
    }
}

static uint32_t xorWords(const uint8_t modulus[NUMBER_BYTES], int first, int second) {
    uint32_t words[MODULUS_WORDS];

    memcpy(words, modulus, sizeof(words));
    return words[first] ^ words[second];
}

static uint32_t getEntryPointKeyOf(const uint8_t modulus[NUMBER_BYTES]) {
    return xorWords(modulus, 27, 31);
}

static uint32_t getKernelThunkKeyOf(const uint8_t modulus[NUMBER_BYTES]) {
    return xorWords(modulus, 28, 29);
}

uint32_t getEntryPointKey(void) {
    return getEntryPointKeyOf(key.modulus);
}

uint32_t getKernelThunkKey(void) {
    return getKernelThunkKeyOf(key.modulus);
}

void changeAddressKeys(XBE_HEADER* header) {
    header->EntryPoint ^= getEntryPointKeyOf(microsoftModulus) ^ getEntryPointKey();
    header->KernelThunkTable ^= getKernelThunkKeyOf(microsoftModulus) ^ getKernelThunkKey();
}

// Signatures

void hashData(uint8_t hash[HASH_LENGTH], const uint8_t* data, uint32_t length) {
    struct SHA1Context context;

    SHA1Reset(&context);
    SHA1Input(&context, (const unsigned char*)&length, sizeof(length));
    SHA1Input(&context, data, length);
    SHA1Result(&context, hash);
}

// In the order of a signature, the last byte first
static void hashHeaders(uint8_t reversedHash[HASH_LENGTH], const XBE_HEADER* header) {
    uint8_t hash[HASH_LENGTH];

    hashData(hash, (const uint8_t*)header + SIGNED_START, header->HeaderSize - SIGNED_START);
    for (int i = 0; i < HASH_LENGTH; i++) {
        reversedHash[i] = hash[HASH_LENGTH - 1 - i];
    }
}

void signHeaders(XBE_HEADER* header) {
    uint8_t   text[NUMBER_BYTES];
    BigNumber number, modulus, privateKey;

    hashHeaders(text, header);
    memset(&text[HASH_LENGTH], 0xFF, NUMBER_BYTES - HASH_LENGTH);
    text[HASH_LENGTH]   = 0;
    text[LAST_BYTE - 1] = 1;
    text[LAST_BYTE]     = 0;

    numberFromBytes(&number, text, NUMBER_BYTES);
    numberFromBytes(&modulus, key.modulus, NUMBER_BYTES);
    numberFromBytes(&privateKey, key.privateKey, NUMBER_BYTES);
    powerModulo(&number, &number, &privateKey, &modulus);
    numberToBytes(header->HeaderSignature, &number);
}

static void decryptSignature(uint8_t text[NUMBER_BYTES], const XBE_HEADER* header) {
    BigNumber number, modulus, exponent;

    numberFromBytes(&number, header->HeaderSignature, NUMBER_BYTES);
    numberFromBytes(&modulus, key.modulus, NUMBER_BYTES);
    numberFromBytes(&exponent, (const uint8_t*)&key.exponent, sizeof(key.exponent));
    powerModulo(&number, &number, &exponent, &modulus);
    numberToBytes(text, &number);
}

// Up to the last two bytes
static bool isFilledWithFF(const uint8_t text[NUMBER_BYTES], int start) {
    for (int i = start; i < LAST_BYTE - 1; i++) {
        if (text[i] != 0xFF) {
            return false;
        }
    }
    return true;
}

// There can be a description of the hash after it, also with the last byte first. Returns its length.
static int getDescriptionLength(const uint8_t text[NUMBER_BYTES]) {
    static const uint8_t longOne[]  = {0x14, 0x04, 0x00, 0x05, 0x1A, 0x02, 0x03, 0x0E, 0x2B, 0x05, 0x06, 0x09, 0x30, 0x21, 0x30};
    static const uint8_t shortOne[] = {0x14, 0x04, 0x1A, 0x02, 0x03, 0x0E, 0x2B, 0x05, 0x06, 0x07, 0x30, 0x1F, 0x30};

    if (memcmp(&text[HASH_LENGTH], longOne, sizeof(longOne)) == 0) {
        return sizeof(longOne);
    }
    if (memcmp(&text[HASH_LENGTH], shortOne, sizeof(shortOne)) == 0) {
        return sizeof(shortOne);
    }
    return 0;
}

// The Xbox does the same checks
bool isSignatureValid(const XBE_HEADER* header) {
    uint8_t hash[HASH_LENGTH], text[NUMBER_BYTES];
    int     end;

    hashHeaders(hash, header);
    decryptSignature(text, header);
    end = HASH_LENGTH + getDescriptionLength(text);
    return memcmp(text, hash, HASH_LENGTH) == 0 && text[end] == 0 && isFilledWithFF(text, end + 1) && text[LAST_BYTE - 1] == 1 &&
           text[LAST_BYTE] == 0;
}

static void printHash(const char* label, const uint8_t hash[HASH_LENGTH]) {
    printf("%s -> ", label);
    for (int i = 0; i < HASH_LENGTH; i++) {
        printf("%02X", hash[i]);
    }
    printf("\n");
}

static void printStep(int number, bool isRight) {
    printf("Padding Step %d:        %s\n", number, isRight ? "pass" : "fail");
}

void printSignatureDetails(const XBE_HEADER* header) {
    uint8_t hash[HASH_LENGTH], text[NUMBER_BYTES];

    hashHeaders(hash, header);
    decryptSignature(text, header);
    printHash("             in File", text);
    printHash("           should be", hash);
    printStep(1, text[HASH_LENGTH] == 0);
    printStep(2, text[LAST_BYTE] == 0);
    printStep(3, text[LAST_BYTE - 1] == 1);
    printStep(4, isFilledWithFF(text, HASH_LENGTH + 1));
    printf("\n");
}
