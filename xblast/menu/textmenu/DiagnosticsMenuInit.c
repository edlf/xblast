// SPDX-License-Identifier: GPL-2.0-or-later

#include "InfoMenuActions.h"
#include "MenuInits.h"
#include "RamTestMenuActions.h"
#include <stddef.h>

TEXTMENU* DiagnosticsMenuInit(void) {
    TEXTMENU* menuPtr = newTextMenu("Diagnostics");

    addMenuItem(menuPtr, "Xbox information", ShowInfo, NULL);
    addMenuItem(menuPtr, "Full RAM test (needs reboot to exit)", showFullRamTest, NULL);
    addMenuItem(menuPtr, "128MB RAM test", showMemTest, NULL);
    addMenuItem(menuPtr, "256MB RAM test", showMemTest256, NULL);
    addMenuItem(menuPtr, "EEPROM", EepromMenuDynamic, NULL);
#ifdef DEV_FEATURES
    addChildMenu(menuPtr, "Developer tools", DeveloperMenuInit());
#endif

    return menuPtr;
}
