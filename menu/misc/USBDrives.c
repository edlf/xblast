/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#include "USBDrives.h"
#include "Gentoox.h"
#include "MenuActions.h"
#include "asm/errno.h"
#include "boot.h"
#include "cromwell.h"
#include "string.h"

// Drives aren't opened yet, that can take a while.
void addUSBDrives(TEXTMENU *menu, void (*open)(void *drive)) {
    for (int i = 0; i < USB_STORAGE_MAX_DRIVES; i++) {
        if (UsbStorageIsAttached(i)) {
            char caption[8];

            sprintf(caption, "usb%d:", i);
            addMenuItemWithValue(menu, caption, open, i);
        }
    }
}

static const char *getErrorText(const int error) {
    switch (error) {
    case -ENODEV:
        return "This drive isn't connected anymore.";
    case -ENOMEDIUM:
        return "There is no card in this drive.";
    case -EOPNOTSUPP:
        return "This kind of drive isn't supported.";
    default:
        return "Unable to read this drive.";
    }
}

bool openUSBDrive(const unsigned int drive, char *title, USB_STORAGE_INFO *info) {
    int result;

    UiHeader(title);
    printk("\n           Checking usb%u", drive); // Some take a while to get ready
    dots();

    result = UsbStorageOpen(drive, info);
    if (result != 0) {
        UiHeader(title);
        printk("\n           %s\n", getErrorText(result));
        UIFooter();
    }
    return result == 0;
}
