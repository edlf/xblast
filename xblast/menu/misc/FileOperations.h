// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef MENU_MISC_FILEOPERATIONS_H_
#define MENU_MISC_FILEOPERATIONS_H_

#include "Drive.h"
#include "dirEntry.h"
#include <stdbool.h>
#include <stdint.h>

#define FOLDER_MAX_ENTRIES 4096

// Called now and then with the file being used. Returns false to stop.
typedef bool (*ProgressFunction)(const char* name, uint64_t done, uint64_t total);

void        sortEntries(DirEntry* entries, int count); // Folders first, then by name

// These return false if they fail, getFileError() tells why. Nothing is ever replaced.
// files are all in the same folder. Folders are used with everything in them.
bool        createFolder(const Drive* drive, const DirEntry* parent, const char* name);
bool        copyFiles(const Drive* from, const DirEntry* files, int count, const Drive* to, const DirEntry* toFolder, ProgressFunction showProgress);
bool        deleteFiles(const Drive* drive, const DirEntry* parent, const DirEntry* files, int count, ProgressFunction showProgress);
const char* getFileError(void);

#endif /* MENU_MISC_FILEOPERATIONS_H_ */
