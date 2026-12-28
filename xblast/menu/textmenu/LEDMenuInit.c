// SPDX-License-Identifier: GPL-2.0-or-later

#include "LEDMenuActions.h"
#include "MenuInits.h"
#include "xblast/settings/xblastSettings.h"
#include <stddef.h>

static void addColor(TEXTMENU* menu, uint8_t color, void (*function)(void*)) {
    addMenuItem(menu, getSpecialSettingString(SpecialSettingsPtrArrayIndexName_LEDColor, color), function, NULL);
}

TEXTMENU* LEDMenuInit(void) {
    TEXTMENU* menuPtr = newTextMenu("LED menu");

    addColor(menuPtr, LED_GREEN, LEDGreen);
    addColor(menuPtr, LED_RED, LEDRed);
    addColor(menuPtr, LED_ORANGE, LEDOrange);
    addColor(menuPtr, LED_CYCLE, LEDCycle);
    addColor(menuPtr, LED_OFF, LEDOff);

    return menuPtr;
}
