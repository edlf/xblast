// SPDX-License-Identifier: GPL-2.0-or-later

#include "DeveloperMenuActions.h"
#include "MenuInits.h"
#include "string.h"
#include "xblast/HardwareIdentifier.h"

TEXTMENU* DeveloperMenuInit(void) {
    TEXTMENU* menuPtr = newTextMenu("Developer tools");

    addMenuItem(menuPtr, "Write LPC I/O", LPCIOWrite, NULL);
    addMenuItem(menuPtr, "Read LPC I/O", LPCIORead, NULL);
    addMenuItem(menuPtr, "Read SMBus", SMBusRead, NULL);
    if (isPureXBlast()) {
        addMenuItem(menuPtr, "Read XBlast GPI/O port", GPIORead, NULL);
    }
    if (isXenium()) {
        addMenuItem(menuPtr, "Print Xenium banks", printXeniumBanks, NULL);
    }
    addMenuItem(menuPtr, "Print BIOS Identifier", printBiosIdentifier, NULL);
    addMenuItem(menuPtr, "Print settings values", settingsPrintData, NULL);

    return menuPtr;
}
