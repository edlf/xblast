// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef _STATUSMESSAGES_H_
#define _STATUSMESSAGES_H_
/**
 * Status messages and LED patterns, from the Gentoox loader.
 * Copyright (C) Thomas "ShALLaX" Pedley (gentoox@shallax.com)
 */

void busyLED(void);
void inputLED(void);
void dots(void);
void printErrorMark(void);
void printWarningMark(void);
void printSuccessMark(void);

// For what should never happen, when going on could do damage. Never returns. The power button still works.
void stopWithError(const char* format, const char* text);
#endif
