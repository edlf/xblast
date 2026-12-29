// SPDX-License-Identifier: GPL-2.0-or-later

/**
 * Xbox LED Pattern setting for Cromwell.
 * Copyright (C) Thomas "ShALLaX" Pedley (gentoox@shallax.com)
 */

#include "LED.h"
#include "i2c.h"
#include "string.h"
// Set the pattern of the LED.
// The pattern must be 4 characters long and must consist
// only of 'r', 'g', 'o' and 'x'.
//
// r = Red
// g = Green
// o = Orange
// x = Off
//
// E.g. rgog will cycle through red, green, orange, green and then loop.
//
// If the pattern string isn't 4 characters in length, nothing is done.
void setLED(const char* pattern) {
    const char* x = pattern;
    int         r, g;

    if (strlen(pattern) == 4) {
        r = g = 0;
        while (*x) {
            r *= 2;
            g *= 2;
            switch (*x) {
            case 'r':
                r++;
                break;
            case 'g':
                g++;
                break;
            case 'o':
                r++;
                g++;
                break;
            }
            x++;
        }
        I2cSetFrontpanelLed(((r << 4) & 0xF0) + (g & 0xF));
    }
}
