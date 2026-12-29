// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * functionsAccessor.c
 *
 *  Created on: May 6, 2017
 *      Author: bennyboy
 */

#include "../../xblast/scriptEngine/functionsAccessor.h"
#include "wrapper.h"
#include <string.h>

struct xLCD xLCD = {20};

uint8_t     cromwellLoop(void) {
    return 1;
}

bool gpiFunction(uint8_t port) {
    return true;
}

bool gpoFunction(uint8_t port, uint8_t value) {
    return true;
}

bool waitFunction(int ms) {
    return true;
}

bool bootFunction(FlashBank bank) {
    return true;
}

bool fanFunction(uint8_t value) {
    return true;
}

bool ledFunction(const char* value) {
    if (strlen(value) != 4 || strspn(value, "rgox") != 4) {
        scriptError("LED pattern must be 4 letters: r, g, o (orange) or x (off)");
    }
    return true;
}

bool lcdPrintFunction(uint8_t line, const char* text, uint8_t stringLength) {
    return true;
}

bool lcdClearLineFunction(uint8_t line) {
    return true;
}
bool lcdResetFunction(void) {
    return true;
}

bool lcdBacklightFunction(uint8_t value) {
    return true;
}

bool lcdPowerFunction(uint8_t value) {
    return true;
}

uint8_t SPIRead(void) {
    return 0;
}

bool SPIWrite(uint8_t data) {
    return true;
}

uint8_t XPADRead(int xpadVariable) {
    return 1;
}

bool emergencyEscape(void) {
    return false;
}
