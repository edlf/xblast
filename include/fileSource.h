// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef _FILESOURCE_H_
#define _FILESOURCE_H_

#include "string.h"
#include <stdbool.h>
#include <stdint.h>

// Where the data of a new file comes from. It doesn't have to fit in memory.
typedef struct {
    // Gets the next bytes of the file. length is a multiple of 512, except at the end of the file. Returning false stops writing.
    bool (*read)(void* context, uint8_t* buffer, uint32_t length);
    void* context;
} FileSource;

// For data that is already in memory. context points to the pointer to it.
static inline bool readFromMemory(void* context, uint8_t* buffer, uint32_t length) {
    const uint8_t** next = context;

    memcpy(buffer, *next, length);
    *next += length;
    return true;
}

#endif
