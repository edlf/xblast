// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * wrapper.h
 *
 *  Created on: May 7, 2017
 *      Author: bennyboy
 */

#ifndef PC_TOOLS_SCRIPTCHECKER_WRAPPER_H_
#define PC_TOOLS_SCRIPTCHECKER_WRAPPER_H_

// What the script engine needs from the rest of XBlast OS

#include <stdbool.h>
#include <stdint.h>

#define TRIGGER_XPAD_KEY_A     0
#define TRIGGER_XPAD_KEY_B     1
#define TRIGGER_XPAD_KEY_X     2
#define TRIGGER_XPAD_KEY_Y     3
#define TRIGGER_XPAD_KEY_BLACK 4
#define TRIGGER_XPAD_KEY_WHITE 5

struct xLCD {
    uint8_t LineSize;
};
extern struct xLCD xLCD;

void               runBackgroundTasks(void);

// Look at every line once, and report the errors instead of stopping
#define CHECK_ONLY true

// position is in the trimmed script. Following errors are for that line.
void checkedLine(int position);
void scriptError(const char* format, ...) __attribute__((format(printf, 1, 2)));

#endif /* PC_TOOLS_SCRIPTCHECKER_WRAPPER_H_ */
