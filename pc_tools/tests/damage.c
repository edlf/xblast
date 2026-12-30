// SPDX-License-Identifier: GPL-2.0-or-later

// Random damage, to find data that makes the firmware use memory it shouldn't. It's the same each time, so that what
// fails can be repeated.

#include "damage.h"
#include "string.h"

static uint32_t seed;

void            startRandom(uint32_t number) {
    seed = number * 2654435761u + 1;
}

uint32_t pickRandom(uint32_t limit) {
    seed = seed * 1103515245 + 12345;
    return (seed >> 8) % limit;
}

uint32_t pickRandomValue(void) {
    static const uint32_t values[] = {0, 1, 2, 0x7FFFFFFF, 0x80000000, 0xFFFFFFFF, 0xFFFFFFF8, 0xFFFF, 0xFFF8, 200000};

    if (pickRandom(3) == 0) {
        return pickRandom(0x10000) << 16 | pickRandom(0x10000);
    }
    return values[pickRandom(sizeof(values) / sizeof(values[0]))] + pickRandom(3) - 1;
}

// Returns the new size
static uint32_t insert(char* text, uint32_t size, uint32_t maxSize, uint32_t position, const char* added, uint32_t addedSize) {
    if (size + addedSize > maxSize) {
        return size;
    }
    memmove(&text[position + addedSize], &text[position], size - position);
    memcpy(&text[position], added, addedSize);
    return size + addedSize;
}

uint32_t damageText(char* text, uint32_t size, uint32_t maxSize) {
    static const char* const parts[] = {"=", "\n", "\r\n", "-1", "99999999999", "255.255.255.255.255", "\"", ";", "0x", "%s%n", " ", "\t", "\xFF", "(", ")", "==", "<<",
                                        "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"};

    for (int left = 1 + pickRandom(8); left > 0; left--) {
        const uint32_t position = pickRandom(size + 1);
        uint32_t       length   = pickRandom(80);

        if (length > size - position) {
            length = size - position;
        }
        switch (pickRandom(4)) {
        case 0: // Another character
            if (position < size) {
                text[position] = pickRandom(256);
            }
            break;
        case 1: // Something is missing
            memmove(&text[position], &text[position + length], size - position - length);
            size -= length;
            break;
        case 2: { // Something is there twice
            char copy[80];

            memcpy(copy, &text[position], length);
            size = insert(text, size, maxSize, pickRandom(size + 1), copy, length);
            break;
        }
        default: {
            const char* const part = parts[pickRandom(sizeof(parts) / sizeof(parts[0]))];

            size                   = insert(text, size, maxSize, position, part, strlen(part));
            break;
        }
        }
    }
    return pickRandom(6) == 0 ? pickRandom(size + 1) : size; // The end can be missing too
}
