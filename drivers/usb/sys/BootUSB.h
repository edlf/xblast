// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef DRIVERS_USB_SYS_BOOTUSB_H_
#define DRIVERS_USB_SYS_BOOTUSB_H_

#include <stdbool.h>
#include <stdint.h>

void BootStopUSB(void);
void BootStartUSB(void);
void USBGetEvents(void);
void USBPoll(void);
// For transfers done by the main loop. Fails if USB is stopped or already in use.
bool USBLock(uint8_t* mask);
void USBUnlock(uint8_t mask);

#endif /* DRIVERS_USB_SYS_BOOTUSB_H_ */
