/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#include "MenuInits.h"
#include "VideoInitialization.h"
#include "VideoMenuActions.h"
#include "boot.h"
#include "string.h"
#include "xblast/HardwareIdentifier.h"

TEXTMENU *VideoMenuInit(void) {
    TEXTMENU              *menuPtr = newTextMenu("Video Settings Menu");
    const unsigned char    flags   = eeprom.VideoFlags[2];
    EEPROM_VidScreenFormat format  = EEPROM_VidScreenFullScreen;

    if (flags & EEPROM_VidScreenWidescreen) {
        format = EEPROM_VidScreenWidescreen;
    } else if (flags & EEPROM_VidScreenLetterbox) {
        format = EEPROM_VidScreenLetterbox;
    }

    addMenuSetting(menuPtr, "TV Standard : ", getVideoStandardText(*((EEPROM_VideoStandard *)&eeprom.VideoStandard)), incrementVideoStandard, decrementVideoStandard, incrementVideoStandard);
    addMenuSetting(menuPtr, "Video format : ", getScreenFormatText(format), incrementVideoformat, decrementVideoformat, incrementVideoformat);
    addMenuToggle(menuPtr, "Enable 480p : ", flags & EEPROM_VidResolutionEnable480p, toggle480p);
    addMenuToggle(menuPtr, "Enable 720p : ", flags & EEPROM_VidResolutionEnable720p, toggle720p);
    addMenuToggle(menuPtr, "Enable 1080i : ", flags & EEPROM_VidResolutionEnable1080i, toggle1080i);
    if (isFrostySupport()) {
        addMenuToggle(menuPtr, "Enable VGA : ", LPCmodSettings.OSsettings.enableVGA, toggleVGA);
    }

    return menuPtr;
}
