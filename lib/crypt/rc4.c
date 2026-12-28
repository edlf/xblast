// SPDX-License-Identifier: GPL-2.0-or-later

#include "rc4.h"

static void swapEntries(uint8_t* table, uint8_t first, uint8_t second) {
    const uint8_t entry = table[first];

    table[first]        = table[second];
    table[second]       = entry;
}

// The key decides how the table is shuffled. Positions are 8 bits, they start again at 0 after 255.
void RC4Init(RC4Context* context, const uint8_t* key, int keyLength) {
    uint8_t other = 0;

    for (int i = 0; i < 256; i++) {
        context->table[i] = i;
    }
    for (int i = 0; i < 256; i++) {
        other += context->table[i] + key[i % keyLength];
        swapEntries(context->table, i, other);
    }
    context->position     = 0;
    context->swapPosition = 0;
}

void RC4Crypt(RC4Context* context, uint8_t* data, int length) {
    uint8_t* table = context->table;

    for (int i = 0; i < length; i++) {
        context->position++;
        context->swapPosition += table[context->position];
        swapEntries(table, context->position, context->swapPosition);

        data[i] ^= table[(uint8_t)(table[context->position] + table[context->swapPosition])];
    }
}
