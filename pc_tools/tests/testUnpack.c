#include "string.h"
#include "tests.h"
#include <stdlib.h>

// The code that unpacks XBlast OS in the XBE
#include "boot_xbe/unpack.c"

// Made with zlib from getByte(), one for each kind of block
static const unsigned char stored[] = {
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
static const unsigned char fixed[] = {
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
static const unsigned char dynamic[] = {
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
static const unsigned char empty[] = {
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

static const struct {
    const unsigned char *data;
    unsigned int         size;
    unsigned int         unpackedSize;
} files[] = {
    { stored,  sizeof(stored),  20},
    {  fixed,   sizeof(fixed),  40},
    {dynamic, sizeof(dynamic), 400},
    {  empty,   sizeof(empty),   0},
};

static unsigned char getByte(unsigned int i) {
    return (i * i * 15 >> 3) % 7 + 'A';
}

// Everything is allocated with its exact size, to find what reads or writes outside
static unsigned int unpackCopy(const unsigned char *data, unsigned int size, unsigned int damagedBit, unsigned int outMax, bool *isRight) {
    unsigned char *const in  = malloc(size + 1);
    unsigned char *const out = malloc(outMax + 1);
    unsigned int         result;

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
            const unsigned int result = unpackCopy(files[i].data, files[i].size, bit, 1000, &isRight);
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
