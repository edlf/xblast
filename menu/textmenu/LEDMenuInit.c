/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#include "LEDMenuActions.h"
#include "MenuInits.h"
#include "include/boot.h"
#include "string.h"
#include "xblast/settings/xblastSettings.h"

static void addColor(TEXTMENU *menu, unsigned char color, void (*function)(void *)) {
    addMenuItem(menu, getSpecialSettingString(SpecialSettingsPtrArrayIndexName_LEDColor, color), function, NULL);
}

TEXTMENU *LEDMenuInit(void) {
    TEXTMENU *menuPtr = newTextMenu("LED menu");

    addColor(menuPtr, LED_GREEN, LEDGreen);
    addColor(menuPtr, LED_RED, LEDRed);
    addColor(menuPtr, LED_ORANGE, LEDOrange);
    addColor(menuPtr, LED_CYCLE, LEDCycle);
    addColor(menuPtr, LED_OFF, LEDOff);

    return menuPtr;
}
