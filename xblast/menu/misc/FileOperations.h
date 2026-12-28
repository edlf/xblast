/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/
#ifndef MENU_MISC_FILEOPERATIONS_H_
#define MENU_MISC_FILEOPERATIONS_H_

#include "BootFAT.h"
#include "BootFATX.h"
#include "dirEntry.h"
#include <stdbool.h>
#include <stdint.h>

#define FOLDER_MAX_ENTRIES 4096

// An open drive, FATX or FAT. Everything that uses the same drive has to share this, there's a cache in it.
typedef struct {
    FATXPartition *partition; // NULL if it isn't FATX, volume is used instead
    FATVolume     *volume;
    DirEntry       root; // Its name is the one of the drive
} Drive;

// Called now and then with the file being used. Returns false to stop.
typedef bool (*ProgressFunction)(const char *name, uint64_t done, uint64_t total);

void        sortEntries(DirEntry *entries, int count);                                            // Folders first, then by name
int         readFolder(const Drive *drive, const DirEntry *folder, DirEntry *entries, int count); // Returns how many, or -1 if it can't be read

// These return false if they fail, getFileError() tells why. Nothing is ever replaced.
// files are all in the same folder. Folders are used with everything in them.
bool        createFolder(const Drive *drive, const DirEntry *parent, const char *name);
bool        copyFiles(const Drive *from, const DirEntry *files, int count, const Drive *to, const DirEntry *toFolder, ProgressFunction showProgress);
bool        deleteFiles(const Drive *drive, const DirEntry *parent, const DirEntry *files, int count, ProgressFunction showProgress);
const char *getFileError(void);

#endif /* MENU_MISC_FILEOPERATIONS_H_ */
