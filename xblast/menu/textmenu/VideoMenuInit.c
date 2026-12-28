// SPDX-License-Identifier: GPL-2.0-or-later

#include "MenuInits.h"
#include "SystemMenuActions.h"
#include "VideoMenuActions.h"
#include "string.h"
#include "xblast/HardwareIdentifier.h"

TEXTMENU* VideoMenuInit(void) {
    TEXTMENU*              menuPtr = newTextMenu("Video/Region settings");
    const uint8_t          flags   = eeprom.VideoFlags[2];
    EEPROM_VidScreenFormat format  = EEPROM_VidScreenFullScreen;

    if (flags & EEPROM_VidScreenWidescreen) {
        format = EEPROM_VidScreenWidescreen;
    } else if (flags & EEPROM_VidScreenLetterbox) {
        format = EEPROM_VidScreenLetterbox;
    }

    menuPtr->hasValueColumn = true;
    addMenuSetting(menuPtr, "TV Standard : ", getVideoStandardText(*((EEPROM_VideoStandard*)&eeprom.VideoStandard)), incrementVideoStandard, decrementVideoStandard, incrementVideoStandard);
    addMenuSetting(menuPtr, "Video format : ", getScreenFormatText(format), incrementVideoformat, decrementVideoformat, incrementVideoformat);
    addMenuToggle(menuPtr, "Enable 480p : ", flags & EEPROM_VidResolutionEnable480p, toggle480p);
    addMenuToggle(menuPtr, "Enable 720p : ", flags & EEPROM_VidResolutionEnable720p, toggle720p);
    addMenuToggle(menuPtr, "Enable 1080i : ", flags & EEPROM_VidResolutionEnable1080i, toggle1080i);
    if (isFrostySupport()) {
        addMenuToggle(menuPtr, "Enable VGA : ", LPCmodSettings.OSsettings.enableVGA, toggleVGA);
    }
    addMenuSetting(menuPtr, "DVD region : ", getDVDRegionText(eeprom.DVDPlaybackKitZone[0]), NULL, decrementDVDRegion, incrementDVDRegion);
    addMenuSetting(menuPtr, "Game region : ", getGameRegionText(getGameRegionValue(&eeprom)), NULL, decrementGameRegion, incrementGameRegion);

    return menuPtr;
}
