/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#include "InfoMenuActions.h"
#include "MenuInits.h"
#include "RamTestMenuActions.h"
#include <stddef.h>

TEXTMENU *DiagnosticsMenuInit(void) {
    TEXTMENU *menuPtr = newTextMenu("Diagnostics");

    addMenuItem(menuPtr, "Xbox information", ShowInfo, NULL);
    addMenuItem(menuPtr, "Full RAM test (needs reboot)", showFullRamTest, NULL);
    addMenuItem(menuPtr, "128MB RAM test", showMemTest, NULL);
    addMenuItem(menuPtr, "256MB RAM test", showMemTest256, NULL);
#ifdef DEV_FEATURES
    addChildMenu(menuPtr, "Developer tools", DeveloperMenuInit());
#endif

    return menuPtr;
}
