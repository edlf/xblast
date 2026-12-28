/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#include "DeveloperMenuActions.h"
#include "MenuInits.h"
#include "XBlastScriptMenuActions.h"
#include "lpcmod_v1.h"
#include "string.h"
#include "xblast/HardwareIdentifier.h"

TEXTMENU *DeveloperMenuInit(void) {
    TEXTMENU *menuPtr = newTextMenu("Developer tools");

    addMenuItem(menuPtr, "Write LPC I/O", LPCIOWrite, NULL);
    addMenuItem(menuPtr, "Read LPC I/O", LPCIORead, NULL);
    addMenuItem(menuPtr, "Read SMBus", SMBusRead, NULL);
    if (fHasHardware == SYSCON_ID_V1 || fHasHardware == SYSCON_ID_V1_TSOP) {
        addMenuItem(menuPtr, "Read XBlast GPI/O port", GPIORead, NULL);
    }
    if (isXenium()) {
        addMenuItem(menuPtr, "Print Xenium banks", printXeniumBanks, NULL);
    }
    addMenuItem(menuPtr, "Print BIOS Identifier", printBiosIdentifier, NULL);
    addMenuItem(menuPtr, "Print settings values", settingsPrintData, NULL);

    return menuPtr;
}
