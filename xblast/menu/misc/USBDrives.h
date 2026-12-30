// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef MENU_MISC_USBDRIVES_H_
#define MENU_MISC_USBDRIVES_H_

#include "TextMenu.h"
#include "drivers/usb/sys/usbstorage.h"
#include <stdbool.h>

// Add an entry for each stick and memory unit connected at this time. open is called with a pointer to its number.
void addUSBDrives(TEXTMENU* menu, void (*open)(void* drive));

// Get a drive ready. If it can't be used, tells the user why and returns false.
bool openUSBDrive(const uint32_t drive, const char* title, USB_STORAGE_INFO* info);

#endif /* MENU_MISC_USBDRIVES_H_ */
