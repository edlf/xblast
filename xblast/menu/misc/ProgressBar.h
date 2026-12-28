// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * ProgressBar.h
 *
 *  Created on: Sep 14, 2016
 *      Author: bennyboy
 */

#ifndef MENU_MISC_PROGRESSBAR_H_
#define MENU_MISC_PROGRESSBAR_H_

#include <stdint.h>

void DisplayProgressBar(int currentVal, int maxVal, uint32_t color);

// Up to doneVal in doneColor, and from there to currentVal in color
void DisplayTwoColorProgressBar(int doneVal, int currentVal, int maxVal, uint32_t doneColor, uint32_t color);

#endif /* MENU_MISC_PROGRESSBAR_H_ */
