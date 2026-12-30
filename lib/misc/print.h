// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * print.h
 *
 *  Created on: Aug 8, 2016
 *      Author: cromwelldev
 */

#ifndef LIB_MISC_PRINT_H_
#define LIB_MISC_PRINT_H_

#include <stddef.h>
#include <stdint.h>

// A line break goes back to the left margin. Texts can be up to 1023 characters long.
int      printk(const char* format, ...) __attribute__((format(printf, 1, 2)));

// The middle of each line is at x, or in the middle of the screen. They return where the next text goes.
uint32_t centerPrintK(int x, int y, const char* format, ...) __attribute__((format(printf, 3, 4)));
uint32_t centerScreenPrintk(int y, const char* format, ...) __attribute__((format(printf, 2, 3)));

// Two parts of a line in the center, each in its own color
void     centerScreenPrintTwoColors(const char* first, uint32_t firstColor, const char* second, uint32_t secondColor);

#endif /* LIB_MISC_PRINT_H_ */
