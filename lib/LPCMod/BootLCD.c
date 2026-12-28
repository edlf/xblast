/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#include "BootLCD.h"
#include "VideoInitialization.h"
#include "boot.h"
#include "lib/LPCMod/BootLPCMod.h"
#include "lib/LPCMod/LCDRingBuffer.h"
#include "lib/cromwell/cromString.h"
#include "lib/time/timeManagement.h"
#include "lpcmod_v1.h"
#include "string.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/settings/xblastSettingsDefs.h"

static void WriteLCDData(unsigned char value);
static void WriteLCDIO(unsigned char data, unsigned char RS, unsigned short wait);
static void WriteLCDInit(void);
static void WriteLCDLine(unsigned char line, bool centered, const char *lineText);

_xLCD       xLCD;

void        BootLCDInit(void) {
    xLCD.enable     = 0;    // Set it unintialized for now.
    xLCD.TimingCMD  = 1700; // Arbitrary but safe.
    xLCD.TimingData = 50;

    for (int line = 0; line < 4; line++) {
        BootLCDUpdateLinesOwnership(line, 0);
    }
    BootLCDSwitchType();

    // Function pointers included in struct for easier access throughout the program.
    xLCD.Init      = WriteLCDInit;
    xLCD.Command   = WriteLCDCommand;
    xLCD.Data      = WriteLCDData;

    xLCD.WriteIO   = WriteLCDIO;

    xLCD.PrintLine = WriteLCDLine;
    xLCD.ClearLine = WriteLCDClearLine;
}

// These come from flash or from xblast.cfg. Everything here assumes they are sane,
// a length of 0 would even cause a division by zero.
static void validateLCDSettings(void) {
    if (LPCmodSettings.LCDsettings.lineLength < 8 || LPCmodSettings.LCDsettings.lineLength > 20) {
        LPCmodSettings.LCDsettings.lineLength = HDD4780_DEFAULT_LINELGTH;
    }
    if (LPCmodSettings.LCDsettings.nbLines < 1 || LPCmodSettings.LCDsettings.nbLines > 4) {
        LPCmodSettings.LCDsettings.nbLines = HDD4780_DEFAULT_NBLINES;
    }
}

void BootLCDSwitchType(void) {
    validateLCDSettings();
    xLCD.LineSize = LPCmodSettings.LCDsettings.lineLength; // Defaults to 4 lines LCDs
    xLCD.nbLines  = LPCmodSettings.LCDsettings.nbLines;    // Defaults to 20 chars/line

    switch (LPCmodSettings.LCDsettings.lcdType) {
    case LCDTYPE_KS0073:
        xLCD.LineStart[0] = 0x00;
        xLCD.LineStart[1] = 0x20; // Check the datasheet if you don't believe me.
        xLCD.LineStart[2] = 0x40;
        xLCD.LineStart[3] = 0x60;
        break;
    default:                      // HD44780 by default
        xLCD.LineStart[0] = 0x00; // 4 lines config is good for smaller LCD too.
        xLCD.LineStart[1] = 0x40;
        xLCD.LineStart[2] = xLCD.LineStart[0] + LPCmodSettings.LCDsettings.lineLength;
        xLCD.LineStart[3] = xLCD.LineStart[1] + LPCmodSettings.LCDsettings.lineLength;
    }
}

static void toggleEN5V(unsigned char value) {
    GenPurposeIOs.EN_5V = value;
    LPCMod_WriteGenPurposeIOs(); // Write to LPC register
}

void setLCDContrast(unsigned char value) {
    float fContrast = ((float)value) / 100.0f;
    fContrast *= 127.0f;
    unsigned char newValue = (unsigned char)fContrast;
    if (newValue == 63) {
        newValue = 64;
    }
    WriteToIO(LCD_CT, newValue);
}

void setLCDBacklight(unsigned char value) {
    if (isXecuter3() == false) // Everything but Xecuter 3
    {
        float fBackLight = ((float)value) / 100.0f;
        fBackLight *= 127.0f;
        unsigned char newValue = (unsigned char)fBackLight;
        if (newValue == 63) {
            newValue = 64;
        }
        WriteToIO(LCD_BL, newValue);
    } else // Xecuter 3
    {
        WriteToIO(X3_DISP_O_LIGHT, (unsigned char)(2.55 * (double)value));
    }
}

void assertInitLCD(void) {
    validateLCDSettings();
    LCDRingBufferInit();

    if (LPCmodSettings.LCDsettings.enable5V == 1 && xLCD.enable != 1) // Display should be ON but is not initialized.
    {
        if (isPureXBlast()) // XBlast Mod only.
        {
            toggleEN5V(LPCmodSettings.LCDsettings.enable5V);
        }

        xLCD.enable = 1;

        if (isLCDContrastSupport()) {
            setLCDContrast(LPCmodSettings.LCDsettings.contrast);
        }

        setLCDBacklight(LPCmodSettings.LCDsettings.backlight);
        wait_ms(10); // Wait a precautionary 10ms before initializing the LCD to let power stabilize.
        WriteLCDInit();
        xLCD.LineSize = LPCmodSettings.LCDsettings.lineLength;
        initialLCDPrint();
    }
    if (LPCmodSettings.LCDsettings.enable5V == 0) {
        xLCD.enable = 0;
        toggleEN5V(LPCmodSettings.LCDsettings.enable5V);
        setLCDContrast(0);
        setLCDBacklight(0);
    }
}


static void WriteLCDInit(void) {
    if (xLCD.enable != 1)
        return;

    // Xecuter 3 only
    if (isXecuter3()) {
        // initialize GP/IO
        WriteToIO(X3_DISP_O_DAT, 0);
        WriteToIO(X3_DISP_O_CMD, 0);
        WriteToIO(X3_DISP_O_DIR_DAT, 0xFF);
        WriteToIO(X3_DISP_O_DIR_CMD, 0x07);
    }
    // It's been at least ~15ms since boot.
    // Start of init, with delay
    xLCD.WriteIO(0x33, 0, 4100); // Use a single call to write twice function set 0b0011 with 4.1ms delay

    xLCD.WriteIO(0x32, 0, 100); // Again a single call to write but this time write 0b0011 in first and 0b0010 in second

    // LCD is now in 4-bit mode.
    xLCD.Command(DISP_FUNCTION_SET | DISP_N_FLAG | DISP_RE_FLAG); // 2 lines and 5x8 dots character resolution.
    xLCD.Command(DISP_SEGRAM_SET);                                // Display OFF, Cursor OFF, Cursor blink OFF.
    xLCD.Command(DISP_EXT_CONTROL | DISP_NW_FLAG);
    xLCD.Command(DISP_FUNCTION_SET | DISP_N_FLAG); // Entry mode,Increment cursor, shift right
    xLCD.Command(DISP_CONTROL | DISP_D_FLAG);      // Display ON.
    xLCD.Command(DISP_CLEAR);
    xLCD.Command(DISP_ENTRY_MODE_SET | DISP_ID_FLAG);
    xLCD.Command(DISP_HOME);
}

void WriteLCDCommand(unsigned char value) {
    if (xLCD.enable != 1)
        return;
    xLCD.WriteIO(value, 0, xLCD.TimingCMD); // RS=0 for commands.
}

static void WriteLCDData(unsigned char value) {
    if (xLCD.enable != 1)
        return;
    xLCD.WriteIO(value, isXecuter3() ? X3_DISPLAY_RS : DISPLAY_RS, xLCD.TimingData);
}

static void WriteLCDIO(unsigned char data, unsigned char RS, unsigned short wait) {
    putInLCDRingBuffer(data, RS, wait);
}

static void WriteLCDLine(unsigned char line, bool centered, const char *lineText) {
    int length = 0;
    int indent = 0;

    if (xLCD.enable != 1 || line >= xLCD.nbLines) {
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

    xLCD.Command(DISP_DDRAM_SET | xLCD.LineStart[line]);
    for (int i = 0; i < xLCD.LineSize; i++) {
        xLCD.Data((i >= indent && i < indent + length) ? lineText[i - indent] : ' ');
    }
}

void WriteLCDClearLine(unsigned char line) {
    WriteLCDLine(line, JUSTIFYLEFT, "");
}

char *getLCDCustomString(unsigned char line) {
    char *const customStrings[4] = {LPCmodSettings.LCDsettings.customString0, LPCmodSettings.LCDsettings.customString1,
                                    LPCmodSettings.LCDsettings.customString2, LPCmodSettings.LCDsettings.customString3};

    return customStrings[line];
}

void initialLCDPrint(void) {
    if (LPCmodSettings.LCDsettings.customTextBoot == 1) {
        for (int line = 0; line < 4; line++) {
            xLCD.PrintLine(line, JUSTIFYLEFT, getLCDCustomString(line));
        }
    } else {
        xLCD.Command(DISP_CLEAR);
        xLCD.PrintLine(0, CENTERSTRING, "XBlast mod V1");
    }
}

void BootLCDUpdateLinesOwnership(unsigned char line, unsigned char fromScript) {
    if (fromScript == SCRIPT_OWNER) {
        xLCD.LineOwner[line] = SCRIPT_OWNER;
        return;
    }

    if (xLCD.LineOwner[line] != SCRIPT_OWNER) {
        if (LPCmodSettings.LCDsettings.customTextBoot && getLCDCustomString(line)[0] != '\0')
            xLCD.LineOwner[line] = CUSTOM_OWNER;
        else
            xLCD.LineOwner[line] = SYSTEM_OWNER;
    }
}
