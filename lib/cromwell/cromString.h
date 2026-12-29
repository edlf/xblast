// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * cromString.h
 *
 *  Created on: Aug 8, 2016
 *      Author: cromwelldev
 */

#ifndef CROMSTRING_H_
#define CROMSTRING_H_

#include <stddef.h>
#include <stdint.h>

int      printk(const char* szFormat, ...);
uint32_t centerPrintK(int XPos, int YPos, const char* szFormat, ...);
uint32_t centerScreenPrintk(int YPos, const char* szFormat, ...);
// Two parts of a line in the center, each in its own color
void     centerScreenPrintTwoColors(const char* first, uint32_t firstColor, const char* second, uint32_t secondColor);

#endif /* CROMSTRING_H_ */
