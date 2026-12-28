#ifndef __DRIVERS_USB_SYS_USBKEY_H__
#define __DRIVERS_USB_SYS_USBKEY_H__

#include <stdbool.h>

void          UsbKeyBoardInit(void);
void          UsbKeyBoardRemove(void);

/* HID usage of the last key pressed, 0 if none. Stays until consumed or too old. */
unsigned char UsbKeyBoardPeekKey(void);
void          UsbKeyBoardConsumeKey(void);

/* True for as long as the key is held down. */
bool          UsbKeyBoardIsKeyHeld(unsigned char key);

#endif
