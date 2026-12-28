/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

// Unpacks XBlast OS, for the XBE and for the loader in boot_rom. The Xbox kernel is still running when the XBE uses it,
// so this can't use fixed addresses. It has no variables outside of the stack and must stay small: what's before the
// compressed image is limited by xbeboot.ld in the XBE and by BL_END_ADDR in flash. The formats are described in RFC
// 1951 and 1952.

#include "unpack.h"
#include <stdbool.h>

#define MAX_CODE_BITS  15
#define LITERAL_CODES  288
#define DISTANCE_CODES 32
#define LENGTH_CODES   19
#define END_OF_BLOCK   256
#define LITERAL_BITS   9 // Codes up to this length are looked up in a table. Longer ones are rare.
#define DISTANCE_BITS  6
#define GZIP_HEADER    10 // Without a file name or other optional fields. That's what gzip -n gives.
#define GZIP_TRAILER   8

typedef struct {
    const uint8_t* in;
    const uint8_t* inEnd;
    uint8_t*       out;
    uint32_t       outSize;
    uint32_t       outMax;
    uint32_t       bits; // Read but not used yet, from the lowest
    uint32_t       bitCount;
    bool           failed;
} Stream;

typedef struct {
    uint16_t  count[MAX_CODE_BITS + 1]; // Codes of each length
    uint16_t* symbols;                  // Sorted by code
    uint16_t* quick;                    // What the next bits are: symbol << 4 | length of its code. 0 if it's longer
    uint32_t  quickBits;
} HuffmanTable;

static void addByte(Stream* stream) {
    stream->bits |= *stream->in++ << stream->bitCount;
    stream->bitCount += 8;
}

// Up to 16
static uint32_t getBits(Stream* stream, uint32_t count) {
    uint32_t value;

    while (stream->bitCount < count) {
        if (stream->in == stream->inEnd) {
            stream->failed = true;
            return 0;
        }
        addByte(stream);
    }

    value = stream->bits & ((1 << count) - 1);
    stream->bits >>= count;
    stream->bitCount -= count;
    return value;
}

static void putByte(Stream* stream, uint8_t value) {
    if (stream->outSize == stream->outMax) {
        stream->failed = true;
        return;
    }
    stream->out[stream->outSize++] = value;
}

// Every value of the next bits that starts with a short code gets its symbol. Codes are stored from their highest bit,
// so they're mirrored here.
static void makeQuickTable(HuffmanTable* table) {
    const uint16_t* symbol = table->symbols;
    const uint32_t  size   = 1 << table->quickBits;
    uint32_t        code   = 0;

    for (int i = 0; i < size; i++) {
        table->quick[i] = 0;
    }
    for (int length = 1; length <= table->quickBits; length++) {
        for (int left = table->count[length]; left > 0; left--) {
            uint32_t bit = 1 << (length - 1);

            for (uint32_t i = code; i < size; i += 1 << length) {
                table->quick[i] = *symbol << 4 | length;
            }
            symbol++;

            // Add 1, from the highest bit to the lowest
            while (code & bit) {
                code ^= bit;
                bit >>= 1;
            }
            code |= bit;
        }
    }
}

// A length of 0 is a symbol that isn't used
static void makeTable(Stream* stream, HuffmanTable* table, const uint8_t* lengths, uint32_t symbolCount) {
    uint16_t next[MAX_CODE_BITS + 1];
    int      unusedCodes = 1;

    for (int i = 0; i <= MAX_CODE_BITS; i++) {
        table->count[i] = 0;
    }
    for (int i = 0; i < symbolCount; i++) {
        table->count[lengths[i]]++;
    }
    table->count[0] = 0;

    next[0]         = 0;
    for (int i = 1; i <= MAX_CODE_BITS; i++) {
        next[i]     = next[i - 1] + table->count[i - 1];
        unusedCodes = unusedCodes * 2 - table->count[i];
        if (unusedCodes < 0) { // More codes than what's possible
            stream->failed = true;
            return;
        }
    }

    for (int i = 0; i < symbolCount; i++) {
        if (lengths[i] != 0) {
            table->symbols[next[lengths[i]]++] = i;
        }
    }
    makeQuickTable(table);
}

static uint32_t getSymbol(Stream* stream, const HuffmanTable* table) {
    uint32_t code  = 0; // Relative to the first one of this length
    uint32_t index = 0;
    uint32_t quick;

    while (stream->bitCount < table->quickBits && stream->in != stream->inEnd) {
        addByte(stream);
    }
    quick = table->quick[stream->bits & ((1 << table->quickBits) - 1)];
    if (quick != 0 && (quick & 0xF) <= stream->bitCount) {
        stream->bits >>= quick & 0xF;
        stream->bitCount -= quick & 0xF;
        return quick >> 4;
    }

    for (int length = 1; length <= MAX_CODE_BITS; length++) {
        code = code * 2 + getBits(stream, 1);
        if (code < table->count[length]) {
            return table->symbols[index + code];
        }
        index += table->count[length];
        code -= table->count[length];
    }

    stream->failed = true;
    return END_OF_BLOCK;
}

static void copyStored(Stream* stream) {
    uint32_t size;

    getBits(stream, stream->bitCount % 8); // Starts at the next byte
    size = getBits(stream, 16);
    if (getBits(stream, 16) != (size ^ 0xFFFF)) {
        stream->failed = true;
    }
    while (size-- > 0 && stream->failed == false) {
        putByte(stream, getBits(stream, 8));
    }
}

static void unpackBlock(Stream* stream, const HuffmanTable* literals, const HuffmanTable* distances) {
    while (stream->failed == false) {
        const uint32_t symbol = getSymbol(stream, literals);
        uint32_t       length, distance, extraBits;

        if (symbol < END_OF_BLOCK) {
            putByte(stream, symbol);
            continue;
        }
        if (symbol == END_OF_BLOCK) {
            return;
        }

        // 257 to 264 are lengths of 3 to 10. Then every 4 symbols have one more bit. 285 is alone.
        length = symbol - 257;
        if (length >= 29) {
            stream->failed = true;
            return;
        }
        if (length == 28) {
            length = 258;
        } else if (length < 8) {
            length += 3;
        } else {
            extraBits = length / 4 - 1;
            length    = ((4 + length % 4) << extraBits) + 3 + getBits(stream, extraBits);
        }

        // The same with 2 symbols
        distance = getSymbol(stream, distances);
        if (distance >= 30) {
            stream->failed = true;
            return;
        }
        if (distance < 4) {
            distance += 1;
        } else {
            extraBits = distance / 2 - 1;
            distance  = ((2 + distance % 2) << extraBits) + 1 + getBits(stream, extraBits);
        }

        if (distance > stream->outSize) {
            stream->failed = true;
        }
        while (length-- > 0 && stream->failed == false) {
            putByte(stream, stream->out[stream->outSize - distance]);
        }
    }
}

static void unpackFixed(Stream* stream, HuffmanTable* literals, HuffmanTable* distances) {
    uint8_t lengths[LITERAL_CODES];

    for (int i = 0; i < LITERAL_CODES; i++) {
        lengths[i] = i < 144 ? 8 : i < 256 ? 9
                               : i < 280   ? 7
                                           : 8;
    }
    makeTable(stream, literals, lengths, LITERAL_CODES);
    for (int i = 0; i < DISTANCE_CODES; i++) {
        lengths[i] = 5;
    }
    makeTable(stream, distances, lengths, DISTANCE_CODES);
    unpackBlock(stream, literals, distances);
}

static void unpackDynamic(Stream* stream, HuffmanTable* literals, HuffmanTable* distances) {
    static const uint8_t order[LENGTH_CODES] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    uint8_t              lengths[LITERAL_CODES + DISTANCE_CODES];
    const uint32_t       literalCount  = getBits(stream, 5) + 257;
    const uint32_t       distanceCount = getBits(stream, 5) + 1;
    const uint32_t       lengthCount   = getBits(stream, 4) + 4;
    uint32_t             i;

    if (literalCount > LITERAL_CODES) {
        stream->failed = true;
        return;
    }

    // The lengths are compressed too
    for (i = 0; i < LENGTH_CODES; i++) {
        lengths[order[i]] = i < lengthCount ? getBits(stream, 3) : 0;
    }
    makeTable(stream, literals, lengths, LENGTH_CODES);

    i = 0;
    while (i < literalCount + distanceCount && stream->failed == false) {
        const uint32_t symbol = getSymbol(stream, literals);
        uint8_t        value  = 0;
        uint32_t       repeat = 1;

        if (symbol < 16) {
            value = symbol;
        } else if (symbol == 16) {
            if (i == 0) {
                stream->failed = true;
                return;
            }
            value  = lengths[i - 1];
            repeat = 3 + getBits(stream, 2);
        } else if (symbol == 17) {
            repeat = 3 + getBits(stream, 3);
        } else {
            repeat = 11 + getBits(stream, 7);
        }

        if (i + repeat > literalCount + distanceCount) {
            stream->failed = true;
            return;
        }
        while (repeat-- > 0) {
            lengths[i++] = value;
        }
    }
    if (stream->failed) {
        return;
    }

    makeTable(stream, literals, lengths, literalCount);
    makeTable(stream, distances, &lengths[literalCount], distanceCount);
    unpackBlock(stream, literals, distances);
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

uint32_t unpackGzip(const uint8_t* in, uint32_t inSize, uint8_t* out, uint32_t outMax) {
    uint16_t     literalSymbols[LITERAL_CODES], literalQuick[1 << LITERAL_BITS];
    uint16_t     distanceSymbols[DISTANCE_CODES], distanceQuick[1 << DISTANCE_BITS];
    HuffmanTable literals, distances;
    Stream       stream;
    bool         isLast;

    if (inSize < GZIP_HEADER + GZIP_TRAILER || readInt(in) != 0x00088B1F) { // Deflate, no optional fields
        return 0;
    }

    stream.in           = in + GZIP_HEADER;
    stream.inEnd        = in + inSize - GZIP_TRAILER;
    stream.out          = out;
    stream.outSize      = 0;
    stream.outMax       = outMax;
    stream.bits         = 0;
    stream.bitCount     = 0;
    stream.failed       = false;

    literals.symbols    = literalSymbols;
    literals.quick      = literalQuick;
    literals.quickBits  = LITERAL_BITS;
    distances.symbols   = distanceSymbols;
    distances.quick     = distanceQuick;
    distances.quickBits = DISTANCE_BITS;

    do {
        isLast = getBits(&stream, 1);
        switch (getBits(&stream, 2)) {
        case 0:
            copyStored(&stream);
            break;
        case 1:
            unpackFixed(&stream, &literals, &distances);
            break;
        case 2:
            unpackDynamic(&stream, &literals, &distances);
            break;
        default:
            stream.failed = true;
            break;
        }
    } while (isLast == false && stream.failed == false);

    if (stream.failed || stream.in != stream.inEnd || stream.bitCount >= 8 ||
        readInt(stream.inEnd) != getCRC32(out, stream.outSize) || readInt(stream.inEnd + 4) != stream.outSize) {
        return 0;
    }
    return stream.outSize;
}
