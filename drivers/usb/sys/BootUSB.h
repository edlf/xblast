/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#ifndef DRIVERS_USB_SYS_BOOTUSB_H_
#define DRIVERS_USB_SYS_BOOTUSB_H_

#include <stdbool.h>
#include <stdint.h>

void BootStopUSB(void);
void BootStartUSB(void);
void USBGetEvents(void);
void USBPoll(void);
// For transfers done by the main loop. Fails if USB is stopped or already in use.
bool USBLock(uint8_t *mask);
void USBUnlock(uint8_t mask);

#endif /* DRIVERS_USB_SYS_BOOTUSB_H_ */
