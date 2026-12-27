/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#include "BootIde.h"
#include "MenuInits.h"
#include "SystemMenuActions.h"
#include "boot.h"
#include "lib/LPCMod/BootLPCMod.h"
#include "lpcmod_v1.h"
#include "string.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/settings/xblastSettings.h"

static char *fanSpeedText;

TEXTMENU    *SystemMenuInit(void) {
    TEXTMENU *menuPtr = newTextMenu("System settings");

    if (fSpecialEdition == SYSCON_ID_V1_PRE_EDITION) {
        char color[MENUCAPTIONSIZE + 1];

        bgColorString(color);
        addMenuSetting(menuPtr, "Background color : ", color, NULL, toggleBGColor, toggleBGColor);
    }

    addMenuItem(menuPtr, "LED", DrawChildTextMenu, LEDMenuInit());
    // Filled when the menu is opened
    fanSpeedText = addMenuSlider(menuPtr, "Fan speed : ", "", decrementFanSpeed, incrementFanSpeed)->szParameter;
    addMenuItem(menuPtr, "Video settings", DrawChildTextMenu, VideoMenuInit());
    addMenuItem(menuPtr, "Network settings", DrawChildTextMenu, NetworkMenuInit());
    addMenuSetting(menuPtr, "DVD region : ", getDVDRegionText(eeprom.DVDPlaybackKitZone[0]), NULL, decrementDVDRegion, incrementDVDRegion);
    addMenuSetting(menuPtr, "Game region : ", getGameRegionText(getGameRegionValue(&eeprom)), NULL, decrementGameRegion, incrementGameRegion);

    return menuPtr;
}

// The fan speed may have changed since the menu was built.
void openSystemMenu(void *menu) {
    followSMCFanSpeed();
    sprintf(fanSpeedText, "%d%%", LPCmodSettings.OSsettings.fanSpeed);
    DrawChildTextMenu(menu);
}
