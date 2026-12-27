#ifndef __DRIVERS_USB_SYS_USBKEY_H__
#define __DRIVERS_USB_SYS_USBKEY_H__

void UsbKeyBoardInit(void);
void UsbKeyBoardRemove(void);

/* HID usage of the last key pressed, 0 if none. Stays until consumed or too old. */
unsigned char UsbKeyBoardPeekKey(void);
void UsbKeyBoardConsumeKey(void);

#endif
