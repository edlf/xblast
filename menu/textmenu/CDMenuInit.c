/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#include "BootIde.h"
#include "CDMenuActions.h"
#include "MenuInits.h"
#include "include/boot.h"
#include "string.h"

TEXTMENU *CDMenuInit(void) {
    TEXTMENU *menuPtr = newTextMenu("CD Menu");

    addMenuItem(menuPtr, "Eject CD", CDEject, NULL);
    addMenuItem(menuPtr, "Inject CD", CDInject, NULL);

    return menuPtr;
}
