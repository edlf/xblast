// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * functionsAccessor.c
 *
 *  Created on: May 6, 2017
 *      Author: bennyboy
 */

#include "functionsAccessor.h"
#include "LED.h"
#include "drivers/usb/sys/xpad.h"
#include "i2c.h"
#include "lib/cromwell/cromSystem.h"
#include "lib/time/timeManagement.h"
#include "string.h"
#include "xblast/PowerManagement.h"
#include "xblast/modchip/BootLCD.h"
#include "xblast/modchip/BootLPCMod.h"
#include "xblast/modchip/Xenium.h"

bool gpiFunction(uint8_t port) {
    LPCMod_ReadIO(NULL);
    if (port) {
        return GenPurposeIOs.GPI1;
    }
    return GenPurposeIOs.GPI0;
}

bool gpoFunction(uint8_t port, uint8_t value) {
    LPCMod_WriteIO(port, value);
    return true;
}

bool waitFunction(int ms) {

    uint32_t startTime = getMS();

    while (cromwellLoop()) {
        if (getMS() >= (startTime + ms)) {
            break;
        }
    }
    return true;
}

bool bootFunction(FlashBank bank) {
    if (bank == FlashBank_512Bank || bank == FlashBank_256Bank || bank == FlashBank_OSBank ||
        getXeniumBank(bank) != NULL) {
        BootModBios(bank);
    } else if (bank == FlashBank_SplitTSOP0Bank || bank == FlashBank_SplitTSOP1Bank || bank == FlashBank_FullTSOPBank) {
        BootOriginalBios(bank);
    } else {
        return false;
    }
    return true;
}
bool fanFunction(uint8_t value) {
    if (value >= 10 && value <= 100) {
        I2CSetFanSpeed(value);
    }
    return true;
}
bool ledFunction(const char* value) {
    setLED(value);
    return true;
}
bool lcdPrintFunction(uint8_t line, const char* text, uint8_t stringLength) {
    char    tempString[xLCD.LineSize + 1];
    uint8_t inputStringLength;
    if (line > (xLCD.nbLines - 1)) {
        return false;
    }

    if (stringLength < xLCD.LineSize) {
        inputStringLength = strlen(text);
        if (inputStringLength < stringLength) {
            stringLength = inputStringLength;
        }
    } else {
        stringLength = xLCD.LineSize;
    }

    strncpy(tempString, text, stringLength);
    tempString[stringLength] = '\0';

    BootLCDUpdateLinesOwnership(line, SCRIPT_OWNER);
    xLCD.PrintLine(line, JUSTIFYLEFT, tempString);

    return true;
}
bool lcdClearLineFunction(uint8_t line) {
    if (line > (xLCD.nbLines - 1)) {
        return false;
    }

    WriteLCDClearLine(line);
    return true;
}
bool lcdResetFunction(void) {
    WriteLCDCommand(0x01); // CLEAR command
    return true;
}
bool lcdBacklightFunction(uint8_t value) {
    setLCDBacklight(value);
    return true;
}
bool lcdPowerFunction(uint8_t value) {
    LPCmodSettings.LCDsettings.enable5V = (value ? 1 : 0);
    assertInitLCD();
    return true;
}

// The highest bit comes first
uint8_t SPIRead(void) {
    uint8_t result = 0;

    for (int i = 0; i < 8; i++) {
        LPCMod_FastWriteIO(0x2, 0); // Reset CLK to 0
        LPCMod_FastWriteIO(0x2, 0x2);
        LPCMod_ReadIO(NULL);
        result = result << 1 | GenPurposeIOs.GPI1;
    }
    return result;
}

bool SPIWrite(uint8_t data) {
    char i;
    for (i = 7; i >= 0; i--) {
        LPCMod_FastWriteIO(0x3, (data >> i) & 0x01);
        LPCMod_FastWriteIO(0x2, 0x2);
    }
    LPCMod_FastWriteIO(0x3, 0);
    return true;
}

uint8_t XPADRead(int xpadVariable) {
    xpadVariable--;
    if (xpadVariable >= TRIGGER_XPAD_KEY_A && xpadVariable <= TRIGGER_XPAD_KEY_WHITE) {
        if (risefall_xpad_BUTTON(xpadVariable) == 1) {
            return xpadVariable + 1;
        }
    }
    return 0;
}

bool emergencyEscape(void) {
    if (risefall_xpad_BUTTON(TRIGGER_XPAD_TRIGGER_RIGHT) &&
        risefall_xpad_BUTTON(TRIGGER_XPAD_TRIGGER_LEFT) &&
        risefall_xpad_STATE(XPAD_STATE_START) &&
        XPAD_current.keys[5]) {
        return true;
    }

    return false;
}
