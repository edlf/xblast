/*
 * functionsAccessor.c
 *
 *  Created on: May 6, 2017
 *      Author: bennyboy
 */

#include "../../xblast/scriptEngine/functionsAccessor.h"
#include "wrapper.h"
#include <string.h>

struct xLCD   xLCD = {20};

unsigned char cromwellLoop(void) {
    return 1;
}

bool gpiFunction(unsigned char port) {
    return true;
}

bool gpoFunction(unsigned char port, unsigned char value) {
    return true;
}

bool waitFunction(int ms) {
    return true;
}

bool bootFunction(FlashBank bank) {
    return true;
}

bool fanFunction(unsigned char value) {
    return true;
}

bool ledFunction(char *value) {
    if (strlen(value) != 4 || strspn(value, "rgox") != 4) {
        scriptError("LED pattern must be 4 letters: r, g, o (orange) or x (off)");
    }
    return true;
}

bool lcdPrintFunction(unsigned char line, char *text, unsigned char stringLength) {
    return true;
}

bool lcdClearLineFunction(unsigned char line) {
    return true;
}
bool lcdResetFunction(void) {
    return true;
}

bool lcdBacklightFunction(unsigned char value) {
    return true;
}

bool lcdPowerFunction(unsigned char value) {
    return true;
}

unsigned char SPIRead(void) {
    return 0;
}

bool SPIWrite(unsigned char data) {
    return true;
}

unsigned char XPADRead(int xpadVariable) {
    return 1;
}

bool emergencyEscape(void) {
    return false;
}
