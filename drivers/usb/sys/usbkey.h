// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef __DRIVERS_USB_SYS_USBKEY_H__
#define __DRIVERS_USB_SYS_USBKEY_H__

#include <stdbool.h>
#include <stdint.h>

void    UsbKeyBoardInit(void);

/* HID usage of the last key pressed, 0 if none. Stays until consumed or too old. */
uint8_t UsbKeyBoardPeekKey(void);
void    UsbKeyBoardConsumeKey(void);

/* What the last key pressed types on a US keyboard, 0 if nothing. Enter is '\n', Backspace '\b' and Escape '\x1b'.
 * Only consumes the key when it types something. */
char    UsbKeyBoardGetCharacter(void);

/* A key was just pressed, even if it was consumed. Also Shift, Ctrl and Alt. */
bool    UsbKeyBoardWasUsed(void);

/* True for as long as the key is held down. */
bool    UsbKeyBoardIsKeyHeld(uint8_t key);

#endif
