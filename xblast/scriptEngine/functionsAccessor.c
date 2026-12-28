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

bool gpiFunction(unsigned char port) {
    LPCMod_ReadIO(NULL);
    if (port)
        return GenPurposeIOs.GPI1;
    return GenPurposeIOs.GPI0;
}

bool gpoFunction(unsigned char port, unsigned char value) {
    LPCMod_WriteIO(port, value);
    return true;
}

bool waitFunction(int ms) {

    unsigned int startTime = getMS();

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
    } else
        return false;
    return true;
}
bool fanFunction(unsigned char value) {
    if (value >= 10 && value <= 100)
        I2CSetFanSpeed(value);
    return true;
}
bool ledFunction(char *value) {
    setLED(value);
    return true;
}
bool lcdPrintFunction(unsigned char line, char *text, unsigned char stringLength) {
    char          tempString[xLCD.LineSize + 1];
    unsigned char inputStringLength;
    if (line > (xLCD.nbLines - 1))
        return false;

    if (stringLength < xLCD.LineSize) {
        inputStringLength = strlen(text);
        if (inputStringLength < stringLength)
            stringLength = inputStringLength;
    } else {
        stringLength = xLCD.LineSize;
    }

    strncpy(tempString, text, stringLength);
    tempString[stringLength] = '\0';

    BootLCDUpdateLinesOwnership(line, SCRIPT_OWNER);
    xLCD.PrintLine(line, JUSTIFYLEFT, tempString);

    return true;
}
bool lcdClearLineFunction(unsigned char line) {
    if (line > (xLCD.nbLines - 1))
        return false;

    WriteLCDClearLine(line);
    return true;
}
bool lcdResetFunction(void) {
    WriteLCDCommand(0x01); // CLEAR command
    return true;
}
bool lcdBacklightFunction(unsigned char value) {
    setLCDBacklight(value);
    return true;
}
bool lcdPowerFunction(unsigned char value) {
    LPCmodSettings.LCDsettings.enable5V = (value ? 1 : 0);
    assertInitLCD();
    return true;
}

unsigned char SPIRead(void) {
    unsigned char i, result = 0;
    for (i = 0; i < 8; i++) {
        result = result << 1;
        LPCMod_FastWriteIO(0x2, 0); // Reset CLK to 0
        LPCMod_FastWriteIO(0x2, 0x2);
        LPCMod_ReadIO(NULL);
        result |= GenPurposeIOs.GPI1 << i;
    }
    return result;
}

bool SPIWrite(unsigned char data) {
    char i;
    for (i = 7; i >= 0; i--) {
        LPCMod_FastWriteIO(0x3, (data >> i) & 0x01);
        LPCMod_FastWriteIO(0x2, 0x2);
    }
    LPCMod_FastWriteIO(0x3, 0);
    return true;
}

unsigned char XPADRead(int xpadVariable) {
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
