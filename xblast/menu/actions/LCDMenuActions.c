/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#include "LCDMenuActions.h"
#include "TextMenu.h"
#include "lpcmod_v1.h"
#include "string.h"
#include "xblast/menu/misc/OnScreenKeyboard.h"
#include "xblast/modchip/BootLCD.h"
#include "xblast/settings/xblastSettingsDefs.h"

void LCDToggleEN5V(void* itemStr) {
    LPCmodSettings.LCDsettings.enable5V = LPCmodSettings.LCDsettings.enable5V ? 0 : 1;
    setMenuToggleText(itemStr, LPCmodSettings.LCDsettings.enable5V);
    assertInitLCD();
}

void LCDChangeLCDType(void* itemStr) {
    BootLCDSwitchType();
    LPCmodSettings.LCDsettings.lcdType = LPCmodSettings.LCDsettings.lcdType ? LCDTYPE_HD44780 : LCDTYPE_KS0073;
    strcpy(itemStr, LPCmodSettings.LCDsettings.lcdType ? "KS0073" : "HD44780");
}

void LCDIncrementBacklight(void* itemStr) {
    if (LPCmodSettings.LCDsettings.backlight < 100) {
        LPCmodSettings.LCDsettings.backlight += 1;
    }
    sprintf(itemStr, "%d%%", LPCmodSettings.LCDsettings.backlight);
    if (LPCmodSettings.LCDsettings.enable5V) {
        setLCDBacklight(LPCmodSettings.LCDsettings.backlight);
    }
}

void LCDDecrementBacklight(void* itemStr) {
    if (LPCmodSettings.LCDsettings.backlight > 0) {
        LPCmodSettings.LCDsettings.backlight -= 1;
    }
    sprintf(itemStr, "%d%%", LPCmodSettings.LCDsettings.backlight);
    if (LPCmodSettings.LCDsettings.enable5V) {
        setLCDBacklight(LPCmodSettings.LCDsettings.backlight);
    }
}

void LCDIncrementContrast(void* itemStr) {
    if (LPCmodSettings.LCDsettings.contrast < 100) {
        LPCmodSettings.LCDsettings.contrast += 1;
    }
    sprintf(itemStr, "%d%%", LPCmodSettings.LCDsettings.contrast);
    if (LPCmodSettings.LCDsettings.enable5V) {
        setLCDContrast(LPCmodSettings.LCDsettings.contrast);
    }
}

void LCDDecrementContrast(void* itemStr) {
    if (LPCmodSettings.LCDsettings.contrast > 0) {
        LPCmodSettings.LCDsettings.contrast -= 1;
    }
    sprintf(itemStr, "%d%%", LPCmodSettings.LCDsettings.contrast);
    if (LPCmodSettings.LCDsettings.enable5V) {
        setLCDContrast(LPCmodSettings.LCDsettings.contrast);
    }
}

void LCDToggleDisplayBootMsg(void* itemStr) {
    LPCmodSettings.LCDsettings.displayMsgBoot = LPCmodSettings.LCDsettings.displayMsgBoot ? 0 : 1;
    setMenuToggleText(itemStr, LPCmodSettings.LCDsettings.displayMsgBoot);
}

void LCDToggledisplayBIOSNameBoot(void* itemStr) {
    LPCmodSettings.LCDsettings.displayBIOSNameBoot = LPCmodSettings.LCDsettings.displayBIOSNameBoot ? 0 : 1;
    setMenuToggleText(itemStr, LPCmodSettings.LCDsettings.displayBIOSNameBoot);
}

void LCDToggledisplayCustomTextBoot(void* itemStr) {
    LPCmodSettings.LCDsettings.customTextBoot = LPCmodSettings.LCDsettings.customTextBoot ? 0 : 1;
    setMenuToggleText(itemStr, LPCmodSettings.LCDsettings.customTextBoot);
    initialLCDPrint();
}

void editCustomString(void* lineNumber) {
    const int line   = *(const int*)lineNumber;
    char*     string = getLCDCustomString(line);

    // The text is only shown where it goes when custom text is used
    OnScreenKeyboard(string, LPCmodSettings.LCDsettings.lineLength, LPCmodSettings.LCDsettings.customTextBoot ? line : 3, FULL_KEYBOARD);
    BootLCDUpdateLinesOwnership(line, 0);
    if (LPCmodSettings.LCDsettings.customTextBoot && xLCD.LineOwner[line] != SCRIPT_OWNER) {
        xLCD.PrintLine(line, JUSTIFYLEFT, string);
    }
}

void LCDDecreaseNbLines(void* itemStr) {
    if (LPCmodSettings.LCDsettings.nbLines > 1) {
        LPCmodSettings.LCDsettings.nbLines = LPCmodSettings.LCDsettings.nbLines >> 1;
    } else {
        LPCmodSettings.LCDsettings.nbLines = 1;
    }

    BootLCDSwitchType();
    initialLCDPrint();
    sprintf(itemStr, "%u", LPCmodSettings.LCDsettings.nbLines);
}

void LCDIncreaseNbLines(void* itemStr) {
    if (LPCmodSettings.LCDsettings.nbLines == 0) {
        LPCmodSettings.LCDsettings.nbLines = 1;
    } else if (LPCmodSettings.LCDsettings.nbLines < 4) {
        LPCmodSettings.LCDsettings.nbLines = LPCmodSettings.LCDsettings.nbLines << 1;
    } else {
        LPCmodSettings.LCDsettings.nbLines = 4;
    }

    BootLCDSwitchType();
    initialLCDPrint();
    sprintf(itemStr, "%u", LPCmodSettings.LCDsettings.nbLines);
}

void LCDDecreaseLineLength(void* itemStr) {
    if (LPCmodSettings.LCDsettings.lineLength > 8) {
        LPCmodSettings.LCDsettings.lineLength -= 1;
    } else {
        LPCmodSettings.LCDsettings.lineLength = 8;
    }

    BootLCDSwitchType();
    initialLCDPrint();
    sprintf(itemStr, "%u", LPCmodSettings.LCDsettings.lineLength);
}

void LCDIncreaseLineLength(void* itemStr) {
    if (LPCmodSettings.LCDsettings.lineLength < 20) {
        LPCmodSettings.LCDsettings.lineLength += 1;
    } else {
        LPCmodSettings.LCDsettings.lineLength = 20;
    }

    BootLCDSwitchType();
    initialLCDPrint();
    sprintf(itemStr, "%u", LPCmodSettings.LCDsettings.lineLength);
}
