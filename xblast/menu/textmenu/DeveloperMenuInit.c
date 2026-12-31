// SPDX-License-Identifier: GPL-2.0-or-later

#include "DeveloperMenuActions.h"
#include "MenuInits.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/modchip/ModchipBanks.h"

TEXTMENU* DeveloperMenuInit(void) {
    TEXTMENU* menuPtr = newTextMenu("Developer tools");

    addMenuItem(menuPtr, "Write LPC I/O", LPCIOWrite, NULL);
    addMenuItem(menuPtr, "Read LPC I/O", LPCIORead, NULL);
    addMenuItem(menuPtr, "Read SMBus", SMBusRead, NULL);
    if (isPureXBlast()) {
        addMenuItem(menuPtr, "Read XBlast GPI/O port", GPIORead, NULL);
    }
    if (hasUserBanks()) {
        addMenuItem(menuPtr, "Print user banks", printUserBanks, NULL);
    }
    addMenuItem(menuPtr, "Print BIOS Identifier", printBiosIdentifier, NULL);
    addMenuItem(menuPtr, "Print settings values", settingsPrintData, NULL);
    addMenuItem(menuPtr, "Print free thread space", printFreeStacks, NULL);

    return menuPtr;
}
