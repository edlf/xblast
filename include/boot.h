// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef _Boot_H_
#define _Boot_H_

#include <stdint.h>

// What the loader that started us is. From the header of the image.
extern uint32_t start_mode;

// Values of start_mode
#define XBE 0
#define ROM 1

extern uint32_t xbox_ram; // In MB

void            BootResetAction(void);

// Clears the screen and shows what's above the icon menu
void            printMainMenuHeader(void);

#endif // _Boot_H_
