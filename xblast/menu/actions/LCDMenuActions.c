// SPDX-License-Identifier: GPL-2.0-or-later

#include "LCDMenuActions.h"
#include "ModchipRegisters.h"
#include "TextMenu.h"
#include "string.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/menu/misc/OnScreenKeyboard.h"
#include "xblast/modchip/BootLCD.h"
#include "xblast/settings/xblastSettings.h"
#include "xblast/settings/xblastSettingsDefs.h"

void LCDToggleEN5V(void* itemStr) {
    xblastSettings.LCDsettings.enable5V = xblastSettings.LCDsettings.enable5V ? 0 : 1;
    setMenuToggleText(itemStr, xblastSettings.LCDsettings.enable5V);
    assertInitLCD();
}

void LCDChangeLCDType(void* itemStr) {
    uint8_t type = xblastSettings.LCDsettings.lcdType + 1;

    if (type == LCDTYPE_US2066 && isModxo() == false) {
        type++;
    }
    if (type >= LCDTYPE_COUNT) {
        type = LCDTYPE_HD44780;
    }
    xblastSettings.LCDsettings.lcdType = type;
    reloadLCDSettings();
    strcpy(itemStr, getLCDTypeName(type));
}

// Goes over the ones that no display has
static void changeAddress(char* text, int step) {
    for (int address = xblastSettings.LCDsettings.i2cAddress + step; address >= 0 && address <= 0xFF; address += step) {
        if (isLCDAddress(address)) {
            xblastSettings.LCDsettings.i2cAddress = address;
            reloadLCDSettings();
            break;
        }
    }
    sprintf(text, "0x%02X", xblastSettings.LCDsettings.i2cAddress);
}

void LCDDecreaseAddress(void* itemStr) {
    changeAddress(itemStr, -1);
}

void LCDIncreaseAddress(void* itemStr) {
    changeAddress(itemStr, 1);
}

static void updateBacklight(char* text) {
    sprintf(text, "%d%%", xblastSettings.LCDsettings.backlight);
    if (xblastSettings.LCDsettings.enable5V) {
        setLCDBacklight(xblastSettings.LCDsettings.backlight);
    }
}

void LCDIncrementBacklight(void* itemStr) {
    if (xblastSettings.LCDsettings.backlight < 100) {
        xblastSettings.LCDsettings.backlight += 1;
    }
    updateBacklight(itemStr);
}

void LCDDecrementBacklight(void* itemStr) {
    if (xblastSettings.LCDsettings.backlight > 0) {
        xblastSettings.LCDsettings.backlight -= 1;
    }
    updateBacklight(itemStr);
}

static void updateContrast(char* text) {
    sprintf(text, "%d%%", xblastSettings.LCDsettings.contrast);
    if (xblastSettings.LCDsettings.enable5V) {
        setLCDContrast(xblastSettings.LCDsettings.contrast);
    }
}

void LCDIncrementContrast(void* itemStr) {
    if (xblastSettings.LCDsettings.contrast < 100) {
        xblastSettings.LCDsettings.contrast += 1;
    }
    updateContrast(itemStr);
}

void LCDDecrementContrast(void* itemStr) {
    if (xblastSettings.LCDsettings.contrast > 0) {
        xblastSettings.LCDsettings.contrast -= 1;
    }
    updateContrast(itemStr);
}

void LCDToggleDisplayBootMsg(void* itemStr) {
    xblastSettings.LCDsettings.displayMsgBoot = xblastSettings.LCDsettings.displayMsgBoot ? 0 : 1;
    setMenuToggleText(itemStr, xblastSettings.LCDsettings.displayMsgBoot);
}

void LCDToggledisplayBIOSNameBoot(void* itemStr) {
    xblastSettings.LCDsettings.displayBIOSNameBoot = xblastSettings.LCDsettings.displayBIOSNameBoot ? 0 : 1;
    setMenuToggleText(itemStr, xblastSettings.LCDsettings.displayBIOSNameBoot);
}

void LCDToggledisplayCustomTextBoot(void* itemStr) {
    xblastSettings.LCDsettings.customTextBoot = xblastSettings.LCDsettings.customTextBoot ? 0 : 1;
    setMenuToggleText(itemStr, xblastSettings.LCDsettings.customTextBoot);
    initialLCDPrint();
}

void editCustomString(void* lineNumber) {
    const int line   = *(const int*)lineNumber;
    char*     string = getLCDCustomString(line);

    // The text is only shown where it goes when custom text is used
    OnScreenKeyboard(string, xblastSettings.LCDsettings.lineLength, xblastSettings.LCDsettings.customTextBoot ? line : 3, FULL_KEYBOARD);
    BootLCDUpdateLinesOwnership(line, SYSTEM_OWNER);
    if (xblastSettings.LCDsettings.customTextBoot && xLCD.LineOwner[line] != SCRIPT_OWNER) {
        WriteLCDLine(line, JUSTIFYLEFT, string);
    }
}

// After the number of lines or their length changed
static void updateSize(char* text, uint8_t size) {
    BootLCDSwitchType();
    initialLCDPrint();
    sprintf(text, "%u", size);
}

void LCDDecreaseNbLines(void* itemStr) {
    if (xblastSettings.LCDsettings.nbLines > 1) {
        xblastSettings.LCDsettings.nbLines = xblastSettings.LCDsettings.nbLines >> 1;
    } else {
        xblastSettings.LCDsettings.nbLines = 1;
    }
    updateSize(itemStr, xblastSettings.LCDsettings.nbLines);
}

void LCDIncreaseNbLines(void* itemStr) {
    if (xblastSettings.LCDsettings.nbLines == 0) {
        xblastSettings.LCDsettings.nbLines = 1;
    } else if (xblastSettings.LCDsettings.nbLines < 4) {
        xblastSettings.LCDsettings.nbLines = xblastSettings.LCDsettings.nbLines << 1;
    } else {
        xblastSettings.LCDsettings.nbLines = 4;
    }
    updateSize(itemStr, xblastSettings.LCDsettings.nbLines);
}

void LCDDecreaseLineLength(void* itemStr) {
    if (xblastSettings.LCDsettings.lineLength > 8) {
        xblastSettings.LCDsettings.lineLength -= 1;
    } else {
        xblastSettings.LCDsettings.lineLength = 8;
    }
    updateSize(itemStr, xblastSettings.LCDsettings.lineLength);
}

void LCDIncreaseLineLength(void* itemStr) {
    if (xblastSettings.LCDsettings.lineLength < 20) {
        xblastSettings.LCDsettings.lineLength += 1;
    } else {
        xblastSettings.LCDsettings.lineLength = 20;
    }
    updateSize(itemStr, xblastSettings.LCDsettings.lineLength);
}
