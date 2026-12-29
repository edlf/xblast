// SPDX-License-Identifier: GPL-2.0-or-later

#include "MenuInits.h"
#include "ResetMenuActions.h"
#include <stddef.h>

TEXTMENU* ResetMenuInit(void) {
    TEXTMENU* menuPtr = newTextMenu("Power Menu");

    addMenuItem(menuPtr, "Power cycle", SlowReboot, NULL);
#ifdef DEV_FEATURES
    addMenuItem(menuPtr, "Reboot (fast)", QuickReboot, NULL);
#endif
    addMenuItem(menuPtr, "Power off", PowerOff, NULL);
    addMenuItem(menuPtr, "Power cycle without saving", SlowRebootNoSave, NULL);
#ifdef DEV_FEATURES
    addMenuItem(menuPtr, "Reboot without saving (fast)", QuickRebootNoSave, NULL);
#endif
    addMenuItem(menuPtr, "Power off without saving", PowerOffNoSave, NULL);
    addMenuItem(menuPtr, "Restart XBlast OS", Restart_Xblast, NULL);

    return menuPtr;
}
