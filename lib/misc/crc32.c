// SPDX-License-Identifier: GPL-2.0-or-later

#include "crc32.h"

#define POLYNOMIAL 0xEDB88320 // The standard one (zip, Ethernet), lowest bit first

// Bit by bit is slower than with a table of 1KB, but we only use it for a few KB at a time.
uint32_t crc32update(uint32_t state, uint8_t octet) {
    state ^= octet;
    for (int bit = 0; bit < 8; bit++) {
        state = (state & 1) ? (state >> 1) ^ POLYNOMIAL : state >> 1;
    }
    return state;
}

uint32_t crc32buf(const uint8_t* buf, uint32_t len) {
    uint32_t state = 0xFFFFFFFF;

    for (uint32_t i = 0; i < len; i++) {
        state = crc32update(state, buf[i]);
    }
    return state;
}
