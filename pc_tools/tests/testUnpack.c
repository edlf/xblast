// SPDX-License-Identifier: GPL-2.0-or-later

#include "string.h"
#include "tests.h"
#include <stdlib.h>

// The code that unpacks XBlast OS in the XBE
#include "boot_xbe/unpack.c"

// Made with zlib from getByte(), one for each kind of block
static const uint8_t stored[] = {
    0x1F,
    0x8B,
    0x08,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x02,
    0x03,
    0x01,
    0x14,
    0x00,
    0xEB,
    0xFF,
    0x41,
    0x42,
    0x41,
    0x43,
    0x43,
    0x45,
    0x45,
    0x41,
    0x42,
    0x45,
    0x46,
    0x43,
    0x45,
    0x42,
    0x44,
    0x42,
    0x45,
    0x43,
    0x46,
    0x45,
    0xDE,
    0xBD,
    0x52,
    0x13,
    0x14,
    0x00,
    0x00,
    0x00,
};
static const uint8_t fixed[] = {
    0x1F,
    0x8B,
    0x08,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x02,
    0x03,
    0x73,
    0x74,
    0x72,
    0x74,
    0x76,
    0x76,
    0x75,
    0x75,
    0x74,
    0x72,
    0x75,
    0x73,
    0x76,
    0x75,
    0x72,
    0x71,
    0x72,
    0x75,
    0x76,
    0x73,
    0x75,
    0x72,
    0x74,
    0x75,
    0x75,
    0x76,
    0x76,
    0x74,
    0x72,
    0x44,
    0x92,
    0x03,
    0x00,
    0xD7,
    0x02,
    0x23,
    0x9C,
    0x28,
    0x00,
    0x00,
    0x00,
};
static const uint8_t dynamic[] = {
    0x1F,
    0x8B,
    0x08,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x02,
    0x03,
    0xED,
    0xC9,
    0x31,
    0x01,
    0x00,
    0x30,
    0x0C,
    0xC3,
    0x30,
    0x6C,
    0x71,
    0xEA,
    0xF2,
    0x87,
    0x54,
    0x16,
    0xBB,
    0xA6,
    0x57,
    0x21,
    0xAD,
    0x06,
    0xB7,
    0x32,
    0xD8,
    0x95,
    0x68,
    0x1B,
    0xF2,
    0xEF,
    0xF9,
    0x1D,
    0xF3,
    0x01,
    0x13,
    0x88,
    0x90,
    0x01,
    0x00,
    0x00,
};
static const uint8_t empty[] = {
    0x1F,
    0x8B,
    0x08,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x02,
    0x03,
    0x03,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
};

// All kinds of blocks one after the other. The first one has codes of up to 15 bits, zlib rarely makes them.
static const uint8_t mixed[] = {
    0x1F,
    0x8B,
    0x08,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x02,
    0x03,
    0x44,
    0xEF,
    0x21,
    0xB5,
    0x6D,
    0xDB,
    0xB6,
    0x6D,
    0xDB,
    0x6A,
    0x8B,
    0x65,
    0xCC,
    0x75,
    0xBE,
    0x8E,
    0x94,
    0x6B,
    0xEB,
    0xFB,
    0xF9,
    0x77,
    0xF0,
    0xE1,
    0x8D,
    0x29,
    0x97,
    0xDA,
    0xFA,
    0x98,
    0x7F,
    0xED,
    0x73,
    0xDF,
    0x77,
    0xFE,
    0xFE,
    0xFE,
    0xFB,
    0xCF,
    0xFD,
    0xF7,
    0x7F,
    0x7F,
    0xFF,
    0xDD,
    0xBF,
    0xFB,
    0xEF,
    0xEF,
    0xFF,
    0xFE,
    0x3B,
    0xFF,
    0xFD,
    0xF7,
    0xF7,
    0xE7,
    0xFE,
    0xDF,
    0xFF,
    0x6F,
    0xFF,
    0xEF,
    0xFF,
    0xB7,
    0xFF,
    0xF7,
    0xFF,
    0xDB,
    0xFF,
    0x1F,
    0x0C,
    0x00,
    0xF3,
    0xFF,
    0x41,
    0x43,
    0x43,
    0x45,
    0x45,
    0x41,
    0x42,
    0x45,
    0x46,
    0x43,
    0x45,
    0x42,
    0x73,
    0x71,
    0x72,
    0x75,
    0x76,
    0x73,
    0x75,
    0x72,
    0x04,
    0x00,
    0xDD,
    0xC9,
    0x9C,
    0xB3,
    0x4E,
    0x00,
    0x00,
    0x00,
};

static const struct {
    const uint8_t* data;
    uint32_t       size;
    uint32_t       unpackedSize;
} files[] = {
    { stored,  sizeof(stored),  20},
    {  fixed,   sizeof(fixed),  40},
    {dynamic, sizeof(dynamic), 400},
    {  empty,   sizeof(empty),   0},
    {  mixed,   sizeof(mixed),  78},
};

static uint8_t getByte(uint32_t i) {
    return (i * i * 15 >> 3) % 7 + 'A';
}

// Everything is allocated with its exact size, to find what reads or writes outside
static uint32_t unpackCopy(const uint8_t* data, uint32_t size, uint32_t damagedBit, uint32_t outMax, bool* isRight) {
    uint8_t* const in  = malloc(size + 1);
    uint8_t* const out = malloc(outMax + 1);
    uint32_t       result;

    memcpy(&in[1], data, size); // Not aligned
    if (damagedBit < size * 8) {
        in[1 + damagedBit / 8] ^= 1 << damagedBit % 8;
    }
    result   = unpackGzip(&in[1], size, &out[1], outMax);
    *isRight = true;
    for (int i = 0; i < result; i++) {
        if (out[1 + i] != getByte(i)) {
            *isRight = false;
        }
    }
    free(in);
    free(out);
    return result;
}

void testUnpack(void) {
    bool isRight;

    startTest("XBE: unpacking each kind of block");
    for (int i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
        CHECK(unpackCopy(files[i].data, files[i].size, -1, files[i].unpackedSize, &isRight) == files[i].unpackedSize && isRight);
        CHECK(unpackCopy(files[i].data, files[i].size, -1, 1000, &isRight) == files[i].unpackedSize && isRight);
    }

    startTest("XBE: a damaged, incomplete or too big image isn't started");
    for (int i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
        for (int bit = 0; bit < files[i].size * 8; bit++) {
            const uint32_t result = unpackCopy(files[i].data, files[i].size, bit, 1000, &isRight);
            if (bit >= 4 * 8 && bit < 10 * 8) { // Date and system, nobody cares
                CHECK(result == files[i].unpackedSize);
            } else {
                CHECK(result == 0 || (result == files[i].unpackedSize && isRight));
            }
        }
        for (int size = 0; size < files[i].size; size++) {
            CHECK(unpackCopy(files[i].data, size, -1, 1000, &isRight) == 0);
        }
        if (files[i].unpackedSize > 0) {
            CHECK(unpackCopy(files[i].data, files[i].size, -1, files[i].unpackedSize - 1, &isRight) == 0);
        }
    }
}
