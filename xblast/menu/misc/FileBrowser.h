/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#ifndef MENU_MISC_FILEBROWSER_H_
#define MENU_MISC_FILEBROWSER_H_

#include "BootFAT.h"
#include "BootFATX.h"
#include "dirEntry.h"
#include <stdbool.h>
#include <stdint.h>

// A folder on the HDD or a USB drive
typedef struct {
    FATXPartition*  partition; // NULL if it isn't FATX, volume is used instead
    FATVolume*      volume;
    const DirEntry* folder;
    const char*     path; // Ends with a backslash only if it's the root of the drive
} BrowsedFolder;

// What to look for, and what to do with it
typedef struct {
    char* title;     // For error messages
    char* emptyText; // Shown for a folder without folders or matching files
    bool (*isMatchingSize)(uint32_t size);
    // Called with the content of the selected file. Has to free the buffer.
    void (*useFile)(uint8_t* buffer, uint32_t size);
} FileBrowserType;

// To select a folder instead of a file
typedef struct {
    char* title;       // Of the list of drives, and for error messages
    char* defaultText; // Entry for the usual folder, in the root of each drive
    // Called with the selected folder, or with the root if isDefault is set. Returns true to close the browser.
    bool (*useFolder)(const BrowsedFolder* folder, bool isDefault);
} FolderBrowserType;

void browseDriveFolders(const FolderBrowserType* type); // Same drives as browseDriveFiles
void browseDriveFiles(const FileBrowserType* type);     // Master HDD, and the USB drives connected at this time
void browseCDFiles(const FileBrowserType* type, const int cdromId);

#endif /* MENU_MISC_FILEBROWSER_H_ */
