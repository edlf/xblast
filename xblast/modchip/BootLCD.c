// SPDX-License-Identifier: GPL-2.0-or-later

#include "BootLCD.h"
#include "ModchipRegisters.h"
#include "lib/misc/backgroundTasks.h"
#include "lib/time/timeManagement.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/modchip/LCDRingBuffer.h"
#include "xblast/modchip/ModchipControl.h"
#include "xblast/modchip/ModxoLCD.h"
#include "xblast/settings/xblastSettingsDefs.h"

// In us
#define COMMAND_TIME 1700 // Arbitrary but safe.
#define DATA_TIME    50

LCDState xLCD;

void     BootLCDInit(void) {
    xLCD.enable = 0; // Set it unintialized for now.
    for (int line = 0; line < 4; line++) {
        BootLCDUpdateLinesOwnership(line, SYSTEM_OWNER);
    }
    BootLCDSwitchType();
}

// These come from flash or from xblast.cfg. Everything here assumes they are sane,
// a length of 0 would even cause a division by zero.
static void validateLCDSettings(void) {
    if (xblastSettings.LCDsettings.lineLength < 8 || xblastSettings.LCDsettings.lineLength > 20) {
        xblastSettings.LCDsettings.lineLength = HDD4780_DEFAULT_LINELGTH;
    }
    if (xblastSettings.LCDsettings.nbLines < 1 || xblastSettings.LCDsettings.nbLines > 4) {
        xblastSettings.LCDsettings.nbLines = HDD4780_DEFAULT_NBLINES;
    }
}

void BootLCDSwitchType(void) {
    validateLCDSettings();
    xLCD.LineSize = xblastSettings.LCDsettings.lineLength;
    xLCD.nbLines  = xblastSettings.LCDsettings.nbLines;

    switch (xblastSettings.LCDsettings.lcdType) {
    case LCDTYPE_KS0073:
    case LCDTYPE_US2066:
        xLCD.LineStart[0] = 0x00;
        xLCD.LineStart[1] = 0x20; // Check the datasheet if you don't believe me.
        xLCD.LineStart[2] = 0x40;
        xLCD.LineStart[3] = 0x60;
        break;
    default:                      // HD44780 by default
        xLCD.LineStart[0] = 0x00; // 4 lines config is good for smaller LCD too.
        xLCD.LineStart[1] = 0x40;
        xLCD.LineStart[2] = xLCD.LineStart[0] + xblastSettings.LCDsettings.lineLength;
        xLCD.LineStart[3] = xLCD.LineStart[1] + xblastSettings.LCDsettings.lineLength;
    }
}

static void toggleEN5V(uint8_t value) {
    GenPurposeIOs.EN_5V = value;
    writeModchipPins(); // Write to LPC register
}

// The registers go from 0 to 127
static uint8_t convertPercent(uint8_t percent) {
    const uint8_t value = percent * 127 / 100;

    return value == 63 ? 64 : value;
}

void setLCDContrast(uint8_t value) {
    if (isModxo()) {
        ModxoLCD_setContrast(value);
    } else {
        WriteToIO(LCD_CT, convertPercent(value));
    }
}

void setLCDBacklight(uint8_t value) {
    if (isXecuter3()) {
        WriteToIO(X3_DISP_O_LIGHT, (uint8_t)(2.55 * (double)value));
    } else if (isModxo()) {
        ModxoLCD_setBacklight(value);
    } else {
        WriteToIO(LCD_BL, convertPercent(value));
    }
}

// It gets 4 bits at a time, but starts in 8-bit mode: each half is a whole command until the 4-bit mode is on.
// Also works if it's already on, or if only the first half of something was sent.
static void start4BitMode(void) {
    putInLCDRingBuffer(0x33, false, 4100); // 8-bit mode, twice
    putInLCDRingBuffer(0x32, false, 100);  // 8-bit mode, then 4-bit mode
}

static void WriteLCDInit(void) {
    if (isXecuter3()) {
        // initialize GP/IO
        WriteToIO(X3_DISP_O_DAT, 0);
        WriteToIO(X3_DISP_O_CMD, 0);
        WriteToIO(X3_DISP_O_DIR_DAT, 0xFF);
        WriteToIO(X3_DISP_O_DIR_CMD, 0x07);
    } else if (isModxo()) {
        ModxoLCD_init();
        if (xblastSettings.LCDsettings.lcdType == LCDTYPE_US2066) {
            ModxoLCD_startUS2066();
            return;
        }
    }

    start4BitMode();
    WriteLCDCommand(DISP_FUNCTION_SET | DISP_N_FLAG | DISP_RE_FLAG); // The next two are extended commands
    WriteLCDCommand(DISP_SEGRAM_SET);
    WriteLCDCommand(DISP_EXT_CONTROL | DISP_NW_FLAG);
    WriteLCDCommand(DISP_FUNCTION_SET | DISP_N_FLAG); // Back to the normal ones. 2 lines and 5x8 dots character resolution.
    WriteLCDCommand(DISP_CONTROL | DISP_D_FLAG);      // Display on, no cursor
    WriteLCDCommand(DISP_CLEAR);
    WriteLCDCommand(DISP_ENTRY_MODE_SET | DISP_ID_FLAG); // The cursor goes to the right
    WriteLCDCommand(DISP_HOME);
}

// Also starts it again if it was already on
static void turnOn(void) {
    BootLCDSwitchType();
    LCDRingBufferInit();
    if (isPureXBlast()) {
        toggleEN5V(1);
    }
    xLCD.enable = 1;

    wait_ms(10); // Wait a precautionary 10ms before initializing the LCD to let power stabilize.
    WriteLCDInit();
    if (isLCDContrastSupport()) {
        setLCDContrast(xblastSettings.LCDsettings.contrast);
    }
    setLCDBacklight(xblastSettings.LCDsettings.backlight);
    initialLCDPrint();
}

static void turnOff(void) {
    LCDRingBufferInit();
    if (isModxo()) {
        if (xLCD.enable) { // Nothing can cut its power
            setLCDBacklight(0);
            start4BitMode();
            WriteLCDCommand(DISP_CONTROL); // Display off
        }
        xLCD.enable = 0;
        return;
    }
    xLCD.enable = 0;
    toggleEN5V(0);
    setLCDContrast(0);
    setLCDBacklight(0);
}

void assertInitLCD(void) {
    validateLCDSettings(); // The menus use them even when it's off
    if (xblastSettings.LCDsettings.enable5V == 0) {
        turnOff();
    } else if (xblastSettings.LCDsettings.enable5V == 1 && xLCD.enable == 0) {
        turnOn();
    }
}

void reloadLCDSettings(void) {
    assertInitLCD();
    if (xLCD.enable) {
        turnOn();
    }
}

void finishLCDText(void) {
    while (isLCDRingBufferBusy()) {
        runBackgroundTasks();
    }
}

void WriteLCDCommand(uint8_t value) {
    if (xLCD.enable) {
        putInLCDRingBuffer(value, false, COMMAND_TIME);
    }
}

void WriteLCDLine(uint8_t line, bool centered, const char* lineText) {
    int length = 0;
    int indent = 0;

    if (xLCD.enable == 0 || line >= xLCD.nbLines) {
        return;
    }

    // Big characters only exist on the screen
    if (lineText[0] == '\2') {
        lineText++;
    }
    while (length < xLCD.LineSize && lineText[length] != '\0') {
        length++;
    }
    if (centered) {
        indent = (xLCD.LineSize - length) / 2;
    }

    WriteLCDCommand(DISP_DDRAM_SET | xLCD.LineStart[line]);
    for (int i = 0; i < xLCD.LineSize; i++) {
        putInLCDRingBuffer((i >= indent && i < indent + length) ? lineText[i - indent] : ' ', true, DATA_TIME);
    }
}

void WriteLCDClearLine(uint8_t line) {
    WriteLCDLine(line, JUSTIFYLEFT, "");
}

char* getLCDCustomString(uint8_t line) {
    char* const customStrings[4] = {xblastSettings.LCDsettings.customString0, xblastSettings.LCDsettings.customString1,
                                    xblastSettings.LCDsettings.customString2, xblastSettings.LCDsettings.customString3};

    return customStrings[line];
}

void initialLCDPrint(void) {
    if (xblastSettings.LCDsettings.customTextBoot == 1) {
        for (int line = 0; line < 4; line++) {
            WriteLCDLine(line, JUSTIFYLEFT, getLCDCustomString(line));
        }
    } else {
        WriteLCDCommand(DISP_CLEAR);
        WriteLCDLine(0, CENTERSTRING, "XBlast mod V1");
    }
}

void BootLCDUpdateLinesOwnership(uint8_t line, uint8_t fromScript) {
    if (fromScript == SCRIPT_OWNER) {
        xLCD.LineOwner[line] = SCRIPT_OWNER;
        return;
    }

    if (xLCD.LineOwner[line] != SCRIPT_OWNER) {
        if (xblastSettings.LCDsettings.customTextBoot && getLCDCustomString(line)[0] != '\0') {
            xLCD.LineOwner[line] = CUSTOM_OWNER;
        } else {
            xLCD.LineOwner[line] = SYSTEM_OWNER;
        }
    }
}
