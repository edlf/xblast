/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#include "BootEEPROM.h"
#include "MenuInits.h"
#include "SystemMenuActions.h"
#include "ToolsMenuActions.h"
#include "lpcmod_v1.h"
#include "string.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/settings/xblastSettings.h"

static TEXTMENU* newSystemMenu(void) {
    TEXTMENU* menuPtr = newTextMenu("System settings");
    char      value[MENUCAPTIONSIZE + 1];

    addChildMenu(menuPtr, "Video settings", VideoMenuInit());
    addChildMenu(menuPtr, "Network settings", NetworkMenuInit());
    if (isLCDSupported()) { // LCD is supported on SmartXX & X3 chips.
        addChildMenu(menuPtr, "LCD settings", LCDMenuInit());
    }
    addChildMenu(menuPtr, "LED", LEDMenuInit());
    sprintf(value, "%d%%", LPCmodSettings.OSsettings.fanSpeed);
    addMenuSlider(menuPtr, "Fan speed : ", value, decrementFanSpeed, incrementFanSpeed);
    if (fSpecialEdition == MODCHIP_ID_V1_PRE_EDITION) {
        bgColorString(value);
        addMenuSetting(menuPtr, "Background color : ", value, NULL, toggleBGColor, toggleBGColor);
    }
    addMenuSetting(menuPtr, "DVD region : ", getDVDRegionText(eeprom.DVDPlaybackKitZone[0]), NULL, decrementDVDRegion, incrementDVDRegion);
    addMenuSetting(menuPtr, "Game region : ", getGameRegionText(getGameRegionValue(&eeprom)), NULL, decrementGameRegion, incrementGameRegion);
#ifdef DEV_FEATURES
    addMenuItem(menuPtr, "Save C:\\XBlast\\xblast.cfg", saveXBlastcfg, NULL);
#endif
    addMenuItem(menuPtr, "Load C:\\XBlast\\xblast.cfg", loadXBlastcfg, NULL);
    // Wipe EEPROM section that holds non-vital data.
    addMenuItem(menuPtr, "Reset system settings", wipeEEPromUserSettings, NULL);

    return menuPtr;
}

// Opened again when all the settings are replaced, to show the new ones.
void SystemMenuDynamic(void* unused) {
    do {
        systemSettingsReplaced = false;
        followSMCFanSpeed(); // May have changed since the last time
        ResetDrawChildTextMenu(newSystemMenu());
    } while (systemSettingsReplaced);
}
