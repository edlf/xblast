// SPDX-License-Identifier: GPL-2.0-or-later

// Unpacks XBlast OS, for the XBE and for the loader in boot_rom. The Xbox kernel is still running when the XBE uses it,
// so this can't use fixed addresses. It has no variables outside of the stack and must stay small: what's before the
// compressed image is limited by xbeboot.ld in the XBE and by BL_END_ADDR in flash.
//
// The main Makefile makes the file: LZMA without a header, then the CRC32 and the size of the result, like at the end of
// a gzip file. LZMA is described in lzma-specification.txt of the LZMA SDK. This only works with lc=0, lp=0 and pb=0,
// other settings need more memory and code. The x86 filter is the one of xz.

#include "unpack.h"
#include <stdbool.h>

#define LZMA_HEADER  5 // A zero, then the first value of "code"
#define FILE_TRAILER 8

#define CHANCE_BITS  11
#define CHANCE_HALF  (1 << (CHANCE_BITS - 1))
#define CHANCE_SPEED 5         // How fast they adapt, less is faster
#define RANGE_MIN    (1 << 24) // Reads another byte below this

#define STATES             12 // What the last few things were
#define STATE_AFTER_MATCH  7  // From this one on, the last thing was a copy
#define MIN_LENGTH         2
#define LENGTH_GROUPS      4 // Lengths of 2, 3, 4, and longer ones have their own distances
#define SLOT_BITS          6
#define FIRST_LONG_SLOT    14 // From this one on, only the lowest bits of the distance have a chance
#define ALIGN_BITS         4
#define MIDDLE_DISTANCES   115 // Used by slots 4 to 13
#define LITERAL_CHANCES    0x300
#define REMEMBERED_MATCHES 4

typedef uint16_t Chance; // That the next bit is 0, out of 1 << CHANCE_BITS

typedef struct {
    Chance isNotShort;
    Chance isLong;
    Chance shortOnes[1 << 3];
    Chance middleOnes[1 << 3];
    Chance longOnes[1 << 8];
} LengthChances;

// Only has values of the type Chance, see unpackLZMA(). About 3.5KB.
typedef struct {
    Chance        isMatch[STATES];
    Chance        isRepeat[STATES]; // Uses one of the last distances again
    Chance        isNotLast[STATES];
    Chance        isNotSecond[STATES];
    Chance        isNotThird[STATES];
    Chance        isNotSingle[STATES]; // Copies more than one byte from the last distance
    LengthChances matchLength;
    LengthChances repeatLength;
    Chance        slots[LENGTH_GROUPS][1 << SLOT_BITS];
    Chance        middle[MIDDLE_DISTANCES];
    Chance        align[1 << ALIGN_BITS];
    Chance        literals[LITERAL_CHANCES];
} Chances;

typedef struct {
    const uint8_t* in;
    const uint8_t* inEnd;
    uint8_t*       out;
    uint32_t       outSize;
    uint32_t       outMax;
    uint32_t       range;
    uint32_t       code; // Always less than range
    bool           failed;
} Stream;

static void fillRange(Stream* stream) {
    if (stream->range >= RANGE_MIN) {
        return;
    }
    stream->range <<= 8;
    stream->code <<= 8;
    if (stream->in == stream->inEnd) {
        stream->failed = true;
        return;
    }
    stream->code |= *stream->in++;
}

static uint32_t getBit(Stream* stream, Chance* chance) {
    uint32_t limit;

    fillRange(stream);
    limit = (stream->range >> CHANCE_BITS) * *chance;
    if (stream->code < limit) {
        stream->range = limit;
        *chance += ((1 << CHANCE_BITS) - *chance) >> CHANCE_SPEED;
        return 0;
    }
    stream->range -= limit;
    stream->code -= limit;
    *chance -= *chance >> CHANCE_SPEED;
    return 1;
}

// Without chances, both values use half of the range. From the highest bit.
static uint32_t getPlainBits(Stream* stream, uint32_t count) {
    uint32_t value = 0;

    while (count-- > 0) {
        fillRange(stream);
        stream->range >>= 1;
        value <<= 1;
        if (stream->code >= stream->range) {
            stream->code -= stream->range;
            value |= 1;
        }
    }
    return value;
}

// The chance of each bit depends on the ones before it. From the highest bit.
static uint32_t getBits(Stream* stream, Chance* chances, uint32_t count) {
    uint32_t value = 1;

    for (uint32_t i = 0; i < count; i++) {
        value = value << 1 | getBit(stream, &chances[value]);
    }
    return value - (1 << count);
}

// The same from the lowest bit
static uint32_t getMirroredBits(Stream* stream, Chance* chances, uint32_t count) {
    uint32_t index = 1;
    uint32_t value = 0;

    for (uint32_t i = 0; i < count; i++) {
        const uint32_t bit = getBit(stream, &chances[index]);

        index              = index << 1 | bit;
        value |= bit << i;
    }
    return value;
}

static void putByte(Stream* stream, uint8_t value) {
    if (stream->outSize == stream->outMax) {
        stream->failed = true;
        return;
    }
    stream->out[stream->outSize++] = value;
}

static void copyBytes(Stream* stream, uint32_t distance, uint32_t length) {
    if (distance > stream->outSize) {
        stream->failed = true;
    }
    while (length-- > 0 && stream->failed == false) {
        putByte(stream, stream->out[stream->outSize - distance]);
    }
}

static void unpackLiteral(Stream* stream, Chance* chances, bool isAfterMatch, uint32_t distance) {
    uint32_t value = 1;

    // The match ended here, so this byte is different from the one it would have copied. That one is used to guess
    // the bits, until the first that isn't the same.
    if (isAfterMatch) {
        const uint32_t other = stream->out[stream->outSize - distance];

        for (int i = 7; i >= 0; i--) {
            const uint32_t otherBit = other >> i & 1;
            const uint32_t bit      = getBit(stream, &chances[((1 + otherBit) << 8) + value]);

            value                   = value << 1 | bit;
            if (bit != otherBit) {
                break;
            }
        }
    }
    while (value < 0x100) {
        value = value << 1 | getBit(stream, &chances[value]);
    }
    putByte(stream, value);
}

static uint32_t getLength(Stream* stream, LengthChances* chances) {
    if (getBit(stream, &chances->isNotShort) == 0) {
        return MIN_LENGTH + getBits(stream, chances->shortOnes, 3);
    }
    if (getBit(stream, &chances->isLong) == 0) {
        return MIN_LENGTH + 8 + getBits(stream, chances->middleOnes, 3);
    }
    return MIN_LENGTH + 16 + getBits(stream, chances->longOnes, 8);
}

// 0 at the end of the data
static uint32_t getDistance(Stream* stream, Chances* chances, uint32_t length) {
    const uint32_t group = length - MIN_LENGTH < LENGTH_GROUPS ? length - MIN_LENGTH : LENGTH_GROUPS - 1;
    const uint32_t slot  = getBits(stream, chances->slots[group], SLOT_BITS);
    uint32_t       extraBits, start;

    // The slot is the highest 2 bits and how many come after them
    if (slot < 4) {
        return slot + 1;
    }
    extraBits = slot / 2 - 1;
    start     = (2 + slot % 2) << extraBits;
    if (slot < FIRST_LONG_SLOT) {
        return start + getMirroredBits(stream, &chances->middle[start - slot], extraBits) + 1;
    }
    start += getPlainBits(stream, extraBits - ALIGN_BITS) << ALIGN_BITS;
    return start + getMirroredBits(stream, chances->align, ALIGN_BITS) + 1;
}

// Moves the distance that's used again to the front
static void repeatDistance(Stream* stream, Chances* chances, uint32_t state, uint32_t* distances) {
    uint32_t index = 1;
    uint32_t distance;

    if (getBit(stream, &chances->isNotSecond[state])) {
        index = 2 + getBit(stream, &chances->isNotThird[state]);
    }
    distance = distances[index];
    for (; index > 0; index--) {
        distances[index] = distances[index - 1];
    }
    distances[0] = distance;
}

static void unpackData(Stream* stream, Chances* chances) {
    uint32_t distances[REMEMBERED_MATCHES] = {1, 1, 1, 1}; // The last one is the first
    uint32_t state                         = 0;

    while (stream->failed == false) {
        const bool isAfterMatch = state >= STATE_AFTER_MATCH;
        uint32_t   length;

        if (getBit(stream, &chances->isMatch[state]) == 0) {
            unpackLiteral(stream, chances->literals, isAfterMatch, distances[0]);
            state = state < 4 ? 0 : state < 10 ? state - 3
                                               : state - 6;
            continue;
        }

        if (getBit(stream, &chances->isRepeat[state]) == 0) {
            length = getLength(stream, &chances->matchLength);
            for (int i = REMEMBERED_MATCHES - 1; i > 0; i--) {
                distances[i] = distances[i - 1];
            }
            distances[0] = getDistance(stream, chances, length);
            if (distances[0] == 0) {
                return;
            }
            state = isAfterMatch ? 10 : 7;
        } else {
            bool isSingle = false;

            if (getBit(stream, &chances->isNotLast[state])) {
                repeatDistance(stream, chances, state, distances);
            } else {
                isSingle = getBit(stream, &chances->isNotSingle[state]) == 0;
            }
            if (isSingle) {
                length = 1;
                state  = isAfterMatch ? 11 : 9;
            } else {
                length = getLength(stream, &chances->repeatLength);
                state  = isAfterMatch ? 11 : 8;
            }
        }
        copyBytes(stream, distances[0], length);
    }
}

// 4 bits at a time: much faster than single bits, and the table is still small
static uint32_t getCRC32(const uint8_t* data, uint32_t size) {
    static const uint32_t table[16] = {
        0x00000000, 0x1DB71064, 0x3B6E20C8, 0x26D930AC, 0x76DC4190, 0x6B6B51F4, 0x4DB26158, 0x5005713C,
        0xEDB88320, 0xF00F9344, 0xD6D6A3E8, 0xCB61B38C, 0x9B64C2B0, 0x86D3D2D4, 0xA00AE278, 0xBDBDF21C};
    uint32_t crc = 0xFFFFFFFF;

    while (size-- > 0) {
        crc ^= *data++;
        crc = (crc >> 4) ^ table[crc & 0xF];
        crc = (crc >> 4) ^ table[crc & 0xF];
    }
    return ~crc;
}

static uint32_t readInt(const uint8_t* data) {
    return data[0] | data[1] << 8 | data[2] << 16 | (uint32_t)data[3] << 24;
}

static void writeInt(uint8_t* data, uint32_t value) {
    for (int i = 0; i < 4; i++) {
        data[i] = value >> i * 8;
    }
}

// The highest byte of most addresses, because they're close
static bool isNearAddress(uint8_t highest) {
    return highest == 0x00 || highest == 0xFF;
}

// The filter changed the relative addresses of CALL and JMP to absolute ones, that repeat more. This is the reverse.
// Other bytes can look like these instructions. "mask" has a bit for each of the last 3 that did and weren't changed, so
// that this decides the same as the filter. From xz, by Igor Pavlov and Lasse Collin.
static void undoFilter(uint8_t* data, uint32_t size) {
    static const uint8_t oldestByte[8] = {0, 1, 2, 2, 3, 3, 3, 3}; // How far back it is, for each mask
    uint32_t             mask          = 0;
    uint32_t             last          = -1;

    for (uint32_t i = 0; i + 5 <= size; i++) {
        uint32_t address;

        if ((data[i] & 0xFE) != 0xE8) {
            continue;
        }
        mask = i - last > 3 ? 0 : mask << (i - last - 1) & 7;
        last = i;
        if (isNearAddress(data[i + 4]) == false ||
            (mask != 0 && (mask == 3 || mask > 4 || isNearAddress(data[i + 4 - oldestByte[mask]])))) {
            mask = mask << 1 | 1;
            continue;
        }

        address = readInt(&data[i + 1]);
        while (1) {
            const uint32_t shift = 32 - oldestByte[mask] * 8;

            address -= i + 5;
            if (mask == 0 || isNearAddress(address >> (shift - 8)) == false) {
                break;
            }
            address ^= (1 << shift) - 1;
        }
        // Only 25 bits are used, the highest one is the sign
        address &= 0x01FFFFFF;
        writeInt(&data[i + 1], address & 0x01000000 ? address | 0xFF000000 : address);
        i += 4;
    }
}

uint32_t unpackLZMA(const uint8_t* in, uint32_t inSize, uint8_t* out, uint32_t outMax) {
    Chances chances;
    Stream  stream;

    if (inSize < LZMA_HEADER + FILE_TRAILER || in[0] != 0) {
        return 0;
    }

    stream.in      = in + LZMA_HEADER;
    stream.inEnd   = in + inSize - FILE_TRAILER;
    stream.out     = out;
    stream.outSize = 0;
    stream.outMax  = outMax;
    stream.range   = 0xFFFFFFFF;
    stream.code    = (uint32_t)in[1] << 24 | in[2] << 16 | in[3] << 8 | in[4];
    stream.failed  = false;

    for (uint32_t i = 0; i < sizeof(chances) / sizeof(Chance); i++) {
        ((Chance*)&chances)[i] = CHANCE_HALF;
    }
    unpackData(&stream, &chances);
    fillRange(&stream);
    if (stream.failed || stream.in != stream.inEnd || stream.code != 0) {
        return 0;
    }

    undoFilter(out, stream.outSize);
    if (readInt(stream.inEnd) != getCRC32(out, stream.outSize) || readInt(stream.inEnd + 4) != stream.outSize) {
        return 0;
    }
    return stream.outSize;
}
