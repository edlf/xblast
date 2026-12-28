/*
 * OnScreenKeyboard.h
 *
 *  Created on: Sep 14, 2016
 *      Author: bennyboy
 */

#ifndef LIB_MISC_ONSCREENKEYBOARD_H_
#define LIB_MISC_ONSCREENKEYBOARD_H_

// Values of kbType
#define FULL_KEYBOARD 0
#define IP_KEYPAD     1
#define HEX_KEYPAD    2

void OnScreenKeyboard(char *string, unsigned char maxLength, unsigned char line, unsigned char kbType);

#endif /* LIB_MISC_ONSCREENKEYBOARD_H_ */
