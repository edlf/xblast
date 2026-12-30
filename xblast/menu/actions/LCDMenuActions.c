// SPDX-License-Identifier: GPL-2.0-or-later

#include "LCDMenuActions.h"
#include "TextMenu.h"
#include "lpcmod_v1.h"
#include "string.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/menu/misc/OnScreenKeyboard.h"
#include "xblast/modchip/BootLCD.h"
#include "xblast/settings/xblastSettings.h"
#include "xblast/settings/xblastSettingsDefs.h"

void LCDToggleEN5V(void* itemStr) {
    LPCmodSettings.LCDsettings.enable5V = LPCmodSettings.LCDsettings.enable5V ? 0 : 1;
    setMenuToggleText(itemStr, LPCmodSettings.LCDsettings.enable5V);
    assertInitLCD();
}

void LCDChangeLCDType(void* itemStr) {
    uint8_t type = LPCmodSettings.LCDsettings.lcdType + 1;

    if (type == LCDTYPE_US2066 && isModxo() == false) {
        type++;
    }
    if (type >= LCDTYPE_COUNT) {
        type = LCDTYPE_HD44780;
    }
    LPCmodSettings.LCDsettings.lcdType = type;
    reloadLCDSettings();
    strcpy(itemStr, getLCDTypeName(type));
}

// Goes over the ones that no display has
static void changeAddress(char* text, int step) {
    for (int address = LPCmodSettings.LCDsettings.i2cAddress + step; address >= 0 && address <= 0xFF; address += step) {
        if (isLCDAddress(address)) {
            LPCmodSettings.LCDsettings.i2cAddress = address;
            reloadLCDSettings();
            break;
        }
    }
    sprintf(text, "0x%02X", LPCmodSettings.LCDsettings.i2cAddress);
}

void LCDDecreaseAddress(void* itemStr) {
    changeAddress(itemStr, -1);
}

void LCDIncreaseAddress(void* itemStr) {
    changeAddress(itemStr, 1);
}

static void updateBacklight(char* text) {
    sprintf(text, "%d%%", LPCmodSettings.LCDsettings.backlight);
    if (LPCmodSettings.LCDsettings.enable5V) {
        setLCDBacklight(LPCmodSettings.LCDsettings.backlight);
    }
}

void LCDIncrementBacklight(void* itemStr) {
    if (LPCmodSettings.LCDsettings.backlight < 100) {
        LPCmodSettings.LCDsettings.backlight += 1;
    }
    updateBacklight(itemStr);
}

void LCDDecrementBacklight(void* itemStr) {
    if (LPCmodSettings.LCDsettings.backlight > 0) {
        LPCmodSettings.LCDsettings.backlight -= 1;
    }
    updateBacklight(itemStr);
}

static void updateContrast(char* text) {
    sprintf(text, "%d%%", LPCmodSettings.LCDsettings.contrast);
    if (LPCmodSettings.LCDsettings.enable5V) {
        setLCDContrast(LPCmodSettings.LCDsettings.contrast);
    }
}

void LCDIncrementContrast(void* itemStr) {
    if (LPCmodSettings.LCDsettings.contrast < 100) {
        LPCmodSettings.LCDsettings.contrast += 1;
    }
    updateContrast(itemStr);
}

void LCDDecrementContrast(void* itemStr) {
    if (LPCmodSettings.LCDsettings.contrast > 0) {
        LPCmodSettings.LCDsettings.contrast -= 1;
    }
    updateContrast(itemStr);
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
    BootLCDUpdateLinesOwnership(line, SYSTEM_OWNER);
    if (LPCmodSettings.LCDsettings.customTextBoot && xLCD.LineOwner[line] != SCRIPT_OWNER) {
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
    if (LPCmodSettings.LCDsettings.nbLines > 1) {
        LPCmodSettings.LCDsettings.nbLines = LPCmodSettings.LCDsettings.nbLines >> 1;
    } else {
        LPCmodSettings.LCDsettings.nbLines = 1;
    }
    updateSize(itemStr, LPCmodSettings.LCDsettings.nbLines);
}

void LCDIncreaseNbLines(void* itemStr) {
    if (LPCmodSettings.LCDsettings.nbLines == 0) {
        LPCmodSettings.LCDsettings.nbLines = 1;
    } else if (LPCmodSettings.LCDsettings.nbLines < 4) {
        LPCmodSettings.LCDsettings.nbLines = LPCmodSettings.LCDsettings.nbLines << 1;
    } else {
        LPCmodSettings.LCDsettings.nbLines = 4;
    }
    updateSize(itemStr, LPCmodSettings.LCDsettings.nbLines);
}

void LCDDecreaseLineLength(void* itemStr) {
    if (LPCmodSettings.LCDsettings.lineLength > 8) {
        LPCmodSettings.LCDsettings.lineLength -= 1;
    } else {
        LPCmodSettings.LCDsettings.lineLength = 8;
    }
    updateSize(itemStr, LPCmodSettings.LCDsettings.lineLength);
}

void LCDIncreaseLineLength(void* itemStr) {
    if (LPCmodSettings.LCDsettings.lineLength < 20) {
        LPCmodSettings.LCDsettings.lineLength += 1;
    } else {
        LPCmodSettings.LCDsettings.lineLength = 20;
    }
    updateSize(itemStr, LPCmodSettings.LCDsettings.lineLength);
}
