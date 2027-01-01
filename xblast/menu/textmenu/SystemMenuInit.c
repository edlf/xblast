// SPDX-License-Identifier: GPL-2.0-or-later

#include "BootVideo.h"
#include "MenuInits.h"
#include "ModchipRegisters.h"
#include "SystemMenuActions.h"
#include "ToolsMenuActions.h"
#include "string.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/settings/xblastSettings.h"

static TEXTMENU* newSystemMenu(void) {
    TEXTMENU* menuPtr = newTextMenu("System settings");
    char      value[MENUCAPTIONSIZE + 1];

    addChildMenu(menuPtr, "Video/Region settings", VideoMenuInit());
    addChildMenu(menuPtr, "Network settings", NetworkMenuInit());
    if (isLCDSupported()) {
        addChildMenu(menuPtr, "LCD settings", LCDMenuInit());
    }
    addChildMenu(menuPtr, "LED", LEDMenuInit());
    sprintf(value, "%d%%", xblastSettings.OSsettings.fanSpeed);
    addMenuSlider(menuPtr, "Fan speed : ", value, decrementFanSpeed, incrementFanSpeed);
    addMenuToggle(menuPtr, "Use UDMA for hard drives : ", xblastSettings.OSsettings.useUDMA, toggleUDMA);
    addMenuSetting(menuPtr, "Theme : ", getTheme()->name, nextTheme, previousTheme, nextTheme);
    addMenuToggle(menuPtr, "Screen saver : ", xblastSettings.OSsettings.screenSaver, toggleScreenSaver);
    getModchipChoiceText(value);
    addMenuSetting(menuPtr, "Modchip : ", value, nextModchip, previousModchip, nextModchip);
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
