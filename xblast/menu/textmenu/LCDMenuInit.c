// SPDX-License-Identifier: GPL-2.0-or-later

#include "LCDMenuActions.h"
#include "MenuInits.h"
#include "ModchipRegisters.h"
#include "config.h"
#include "string.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/settings/xblastSettings.h"
#include "xblast/settings/xblastSettingsDefs.h"

TEXTMENU* LCDMenuInit(void) {
    TEXTMENU*   menuPtr  = newTextMenu("LCD settings");
    const char* typeName = getLCDTypeName(xblastSettings.LCDsettings.lcdType);
    char        value[20];

    menuPtr->hasValueColumn = true;
    addMenuToggle(menuPtr, "Enable LCD ", xblastSettings.LCDsettings.enable5V, LCDToggleEN5V);
    addMenuSetting(menuPtr, "LCD type ", typeName != NULL ? typeName : "Unknown", LCDChangeLCDType, LCDChangeLCDType, LCDChangeLCDType);
    if (isModxo()) {
        sprintf(value, "0x%02X", xblastSettings.LCDsettings.i2cAddress);
        addMenuSetting(menuPtr, "I2C address ", value, NULL, LCDDecreaseAddress, LCDIncreaseAddress);
    }

    sprintf(value, "%u", xblastSettings.LCDsettings.nbLines);
    addMenuSetting(menuPtr, "Number of lines ", value, NULL, LCDDecreaseNbLines, LCDIncreaseNbLines);

    sprintf(value, "%u", xblastSettings.LCDsettings.lineLength);
    addMenuSetting(menuPtr, "Line's length ", value, NULL, LCDDecreaseLineLength, LCDIncreaseLineLength);

    sprintf(value, "%d%%", xblastSettings.LCDsettings.backlight);
    addMenuSlider(menuPtr, "Backlight ", value, LCDDecrementBacklight, LCDIncrementBacklight);

    // No need to display contrast settings if SmartXX OPX or Xecuter 3 is detected, they do not support it.
    if (isLCDContrastSupport()) {
        sprintf(value, "%d%%", xblastSettings.LCDsettings.contrast);
        addMenuSlider(menuPtr, "Contrast ", value, LCDDecrementContrast, LCDIncrementContrast);
    }

    addMenuToggle(menuPtr, "Display message at boot ", xblastSettings.LCDsettings.displayMsgBoot, LCDToggleDisplayBootMsg);
    addMenuToggle(menuPtr, "Display booting BIOS name ", xblastSettings.LCDsettings.displayBIOSNameBoot, LCDToggledisplayBIOSNameBoot);
    addMenuToggle(menuPtr, "Display custom text ", xblastSettings.LCDsettings.customTextBoot, LCDToggledisplayCustomTextBoot);
    addMenuItemWithValue(menuPtr, "Custom line 1", editCustomString, 0);
    addMenuItemWithValue(menuPtr, "Custom line 2", editCustomString, 1);
    addMenuItemWithValue(menuPtr, "Custom line 3", editCustomString, 2);
    addMenuItemWithValue(menuPtr, "Custom line 4", editCustomString, 3);

    return menuPtr;
}
