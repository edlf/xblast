/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#include "BootIde.h"
#include "EepromEditMenuActions.h"
#include "FlashMenuActions.h"
#include "MenuInits.h"
#include "WebServerOps.h"
#include "lpcmod_v1.h"
#include "string.h"

TEXTMENU *eepromEditMenuDynamic(void) {
    TEXTMENUITEM *itemPtr;
    TEXTMENU     *menuPtr;

    menuPtr = calloc(1, sizeof(TEXTMENU));
    strcpy(menuPtr->szCaption, "Edit EEPROM content");

    itemPtr = calloc(1, sizeof(TEXTMENUITEM));
    strcpy(itemPtr->szCaption, "Show edited EEPROM image content");
    itemPtr->functionPtr     = displayEditEEPROMBuffer;
    itemPtr->functionDataPtr = NULL;
    TextMenuAddItem(menuPtr, itemPtr);
    /*
        itemPtr = calloc(1, sizeof(TEXTMENUITEM));
        strcpy(itemPtr->szCaption, "Edit HDD password");
        itemPtr->functionPtr=NULL;
        itemPtr->functionDataPtr = NULL;
        TextMenuAddItem(menuPtr, itemPtr);

        itemPtr = calloc(1, sizeof(TEXTMENUITEM));
        strcpy(itemPtr->szCaption, "Edit Serial number");
        itemPtr->functionPtr=NULL;
        itemPtr->functionDataPtr = NULL;
        TextMenuAddItem(menuPtr, itemPtr);
    */
    itemPtr = calloc(1, sizeof(TEXTMENUITEM));
    strcpy(itemPtr->szCaption, "Edit MAC address");
    itemPtr->functionPtr     = editMACAddress;
    itemPtr->functionDataPtr = NULL;
    TextMenuAddItem(menuPtr, itemPtr);
    /*
        itemPtr = calloc(1, sizeof(TEXTMENUITEM));
        strcpy(itemPtr->szCaption, "Edit Online key");
        itemPtr->functionPtr=NULL;
        itemPtr->functionDataPtr = NULL;
        TextMenuAddItem(menuPtr, itemPtr);
    */
    if (tsaHarddiskInfo[0].m_fDriveExists && tsaHarddiskInfo[0].m_fAtapi == 0) {
        itemPtr = calloc(1, sizeof(TEXTMENUITEM));
        strcpy(itemPtr->szCaption, "Restore from file");
        itemPtr->functionPtr = restoreEEPROMFromFile;
        TextMenuAddItem(menuPtr, itemPtr);
    }

    itemPtr = calloc(1, sizeof(TEXTMENUITEM));
    strcpy(itemPtr->szCaption, "Restore from network");
    itemPtr->functionPtr                      = enableNetflash;
    itemPtr->functionDataPtr                  = malloc(sizeof(WebServerOps));
    *(WebServerOps *)itemPtr->functionDataPtr = WebServerOps_EEPROMFlash;
    itemPtr->dataPtrAlloc                     = true;
    TextMenuAddItem(menuPtr, itemPtr);

    itemPtr = calloc(1, sizeof(TEXTMENUITEM));
    strcpy(itemPtr->szCaption, "Brute Force Fix EEPROM");
    itemPtr->functionPtr     = bruteForceFixDisplayresult;
    itemPtr->functionDataPtr = NULL;
    TextMenuAddItem(menuPtr, itemPtr);

    itemPtr = calloc(1, sizeof(TEXTMENUITEM));
    strcpy(itemPtr->szCaption, "Last resort recovery");
    itemPtr->functionPtr     = LastResortRecovery;
    itemPtr->functionDataPtr = NULL;
    TextMenuAddItem(menuPtr, itemPtr);

    itemPtr = calloc(1, sizeof(TEXTMENUITEM));
    strcpy(itemPtr->szCaption, "Save to EEPROM and reboot");
    itemPtr->functionPtr     = confirmSaveToEEPROMChip;
    itemPtr->functionDataPtr = NULL;
    TextMenuAddItem(menuPtr, itemPtr);

    return menuPtr;
}
