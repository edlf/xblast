/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#include "LEDMenuActions.h"
#include "BootEEPROM.h"
#include "boot.h"
#include "lib/LPCMod/Xenium.h"
#include "video.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/settings/xblastSettingsDefs.h"
#include <stddef.h>

static void setLEDColor(char *pattern, unsigned char color) {
    setLED(pattern);
    if (isXenium()) {
        Xenium_setLED(color);
    }
    LPCmodSettings.OSsettings.LEDColor = color;
}

void LEDGreen(void *whatever) {
    setLEDColor("gggg", LED_GREEN);
}

void LEDRed(void *whatever) {
    setLEDColor("rrrr", LED_RED);
}

void LEDOrange(void *whatever) {
    setLEDColor("oooo", LED_ORANGE);
}

void LEDCycle(void *whatever) {
    setLEDColor("rgog", LED_CYCLE);
}

void LEDOff(void *whatever) {
    setLEDColor("xxxx", LED_OFF);
}

void LEDFirstBoot(void *whatever) {
    setLED("roro");
    LPCmodSettings.OSsettings.LEDColor = LED_GREEN; // Just in case
}

void initialSetLED(unsigned char ledChoice) {
    if (ledChoice == LED_RED)
        LEDRed(NULL);
    else if (ledChoice == LED_ORANGE)
        LEDOrange(NULL);
    else if (ledChoice == LED_CYCLE)
        LEDCycle(NULL);
    else if (ledChoice == LED_OFF)
        LEDOff(NULL);
    else
        LEDGreen(NULL);
}
