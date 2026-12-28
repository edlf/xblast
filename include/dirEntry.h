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
} DirEntry;

#endif
