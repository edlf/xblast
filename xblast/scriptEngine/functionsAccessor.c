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
#include "lib/misc/backgroundTasks.h"
#include "lib/time/timeManagement.h"
#include "string.h"
#include "xblast/PowerManagement.h"
#include "xblast/modchip/BootLCD.h"
#include "xblast/modchip/ModchipBanks.h"
#include "xblast/modchip/ModchipControl.h"

bool gpiFunction(uint8_t port) {
    readModchipPins();
    if (port) {
        return GenPurposeIOs.GPI1;
    }
    return GenPurposeIOs.GPI0;
}

bool gpoFunction(uint8_t port, uint8_t value) {
    changeModchipPins(port, value);
    return true;
}

bool waitFunction(int ms) {

    uint32_t startTime = getMS();

    while (true) {
        runBackgroundTasks();
        if (getMS() >= (startTime + ms)) {
            break;
        }
    }
    return true;
}

bool bootFunction(FlashBank bank) {
    if (bank == FlashBank_512Bank || bank == FlashBank_256Bank || bank == FlashBank_OSBank ||
        findUserBank(bank) != NULL) {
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
        smcSetFanSpeed(value);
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
    WriteLCDLine(line, JUSTIFYLEFT, tempString);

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
    WriteLCDCommand(DISP_CLEAR);
    return true;
}
bool lcdBacklightFunction(uint8_t value) {
    setLCDBacklight(value);
    return true;
}
bool lcdPowerFunction(uint8_t value) {
    xblastSettings.LCDsettings.enable5V = (value ? 1 : 0);
    assertInitLCD();
    return true;
}

// The highest bit comes first
uint8_t SPIRead(void) {
    uint8_t result = 0;

    for (int i = 0; i < 8; i++) {
        changeModchipPinsFast(SPI_CLOCK, 0);
        changeModchipPinsFast(SPI_CLOCK, SPI_CLOCK);
        readModchipPins();
        result = result << 1 | GenPurposeIOs.GPI1;
    }
    return result;
}

bool SPIWrite(uint8_t data) {
    for (int i = 7; i >= 0; i--) {
        changeModchipPinsFast(SPI_CLOCK | SPI_DATA, (data >> i) & SPI_DATA); // Clock to 0, with the next bit
        changeModchipPinsFast(SPI_CLOCK, SPI_CLOCK);
    }
    changeModchipPinsFast(SPI_CLOCK | SPI_DATA, 0);
    return true;
}

uint8_t XPADRead(int xpadVariable) {
    xpadVariable--;
    if (xpadVariable >= TRIGGER_XPAD_KEY_A && xpadVariable <= TRIGGER_XPAD_KEY_WHITE) {
        if (isButtonPressed(xpadVariable)) {
            return xpadVariable + 1;
        }
    }
    return 0;
}

bool emergencyEscape(void) {
    if (isRightTriggerHeld() &&
        isLeftTriggerHeld() &&
        isStartPressed() &&
        isWhiteHeld()) {
        return true;
    }

    return false;
}
