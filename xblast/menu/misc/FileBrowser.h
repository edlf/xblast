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

#include <stdbool.h>
#include <stdint.h>

// What to look for, and what to do with it
typedef struct {
    char *title;     // For error messages
    char *emptyText; // Shown for a folder without folders or matching files
    bool (*isMatchingSize)(uint32_t size);
    // Called with the content of the selected file. Has to free the buffer.
    void (*useFile)(unsigned char *buffer, uint32_t size);
} FileBrowserType;

void browseDriveFiles(const FileBrowserType *type); // Master HDD, and the USB drives connected at this time
void browseCDFiles(const FileBrowserType *type, const int cdromId);

#endif /* MENU_MISC_FILEBROWSER_H_ */
