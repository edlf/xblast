/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#ifndef MENU_MISC_USBDRIVES_H_
#define MENU_MISC_USBDRIVES_H_

#include "TextMenu.h"
#include "drivers/usb/sys/usbstorage.h"
#include <stdbool.h>

// Add an entry for each stick and memory unit connected at this time. open is called with a pointer to its number.
void addUSBDrives(TEXTMENU *menu, void (*open)(void *drive));

// Get a drive ready. If it can't be used, tells the user why and returns false.
bool openUSBDrive(const unsigned int drive, char *title, USB_STORAGE_INFO *info);

#endif /* MENU_MISC_USBDRIVES_H_ */
