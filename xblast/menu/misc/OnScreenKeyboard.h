// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * OnScreenKeyboard.h
 *
 *  Created on: Sep 14, 2016
 *      Author: bennyboy
 */

#ifndef LIB_MISC_ONSCREENKEYBOARD_H_
#define LIB_MISC_ONSCREENKEYBOARD_H_

#include <stdbool.h>
#include <stdint.h>

// Values of kbType
#define FULL_KEYBOARD 0
#define IP_KEYPAD     1
#define HEX_KEYPAD    2
#define DIGIT_KEYPAD  3

// The longest text that can be edited, without the terminating character
#define KEYBOARD_MAX_LENGTH 32

// Returns false if it was cancelled. The text is unchanged then.
bool OnScreenKeyboard(char* string, uint8_t maxLength, uint8_t line, uint8_t kbType);

#endif /* LIB_MISC_ONSCREENKEYBOARD_H_ */
