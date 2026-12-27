/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#include "MenuInits.h"
#include "ResetMenuActions.h"
#include "boot.h"
#include "string.h"

TEXTMENU *ResetMenuInit(void) {
    TEXTMENU *menuPtr = newTextMenu("Power Menu");

    addMenuItem(menuPtr, "Reboot", SlowReboot, NULL);
#ifdef DEV_FEATURES
    addMenuItem(menuPtr, "Reboot (fast)", QuickReboot, NULL);
#endif
    addMenuItem(menuPtr, "Power off", PowerOff, NULL);
    addMenuItem(menuPtr, "Reboot without saving", SlowRebootNoSave, NULL);
#ifdef DEV_FEATURES
    addMenuItem(menuPtr, "Reboot without saving (fast)", QuickRebootNoSave, NULL);
#endif
    addMenuItem(menuPtr, "Power off without saving", PowerOffNoSave, NULL);
    addMenuItem(menuPtr, "Restart XBlast OS", Restart_Xblast, NULL);

    return menuPtr;
}
