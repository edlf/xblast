// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef MENU_MISC_FILEBROWSER_H_
#define MENU_MISC_FILEBROWSER_H_

#include "Drive.h"
#include "dirEntry.h"
#include <stdbool.h>
#include <stdint.h>

// A folder on the HDD or a USB drive
typedef struct {
    const Drive*    drive;
    const DirEntry* folder;
    const char*     path; // Ends with a backslash only if it's the root of the drive
} BrowsedFolder;

// What to look for, and what to do with it
typedef struct {
    const char* title;     // For error messages
    const char* emptyText; // Shown for a folder without folders or matching files
    bool (*isMatchingSize)(uint32_t size);
    // Called with the content of the selected file. Has to free the buffer.
    void (*useFile)(uint8_t* buffer, uint32_t size, const char* name);
} FileBrowserType;

// To select a folder instead of a file
typedef struct {
    const char* title;       // Of the list of drives, and for error messages
    const char* defaultText; // Entry for the usual folder, in the root of each drive
    // Called with the selected folder, or with the root if isDefault is set. Returns true to close the browser.
    bool (*useFolder)(const BrowsedFolder* folder, bool isDefault);
} FolderBrowserType;

void browseDriveFolders(const FolderBrowserType* type); // Same drives as browseDriveFiles
void browseDriveFiles(const FileBrowserType* type);     // Master HDD, and the USB drives connected at this time
void browseCDFiles(const FileBrowserType* type, const int cdromId);

#endif /* MENU_MISC_FILEBROWSER_H_ */
