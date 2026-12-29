// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef _DIRENTRY_H_
#define _DIRENTRY_H_

#include <stdbool.h>
#include <stdint.h>

#define DIRENTRY_NAME_MAX 110 // Longest name on a Joliet disc. FATX names are shorter, longer ones on FAT are cut.

// A file or folder, on HDD, USB drive or CD
typedef struct {
    char     name[DIRENTRY_NAME_MAX + 1];
    bool     isDirectory;
    uint32_t start; // First cluster on FATX and FAT, first sector on CD
    uint32_t size;

    // Only for FATX, 0 elsewhere. When it was changed:
    uint16_t date; // Bits 15-9: years since 2000, 8-5: month, 4-0: day
    uint16_t time; // Bits 15-11: hours, 10-5: minutes, 4-0: seconds / 2

    // Only for exFAT
    bool     isContiguous; // The clusters follow each other, they aren't chained
    uint32_t unwritten;    // How much of the end of the file was never written. It reads as 0.
} DirEntry;

// How far a file was read, starts with zeros
typedef struct {
    uint32_t offset;
    uint32_t cluster; // Of the last byte that was read
} FilePosition;

#endif
