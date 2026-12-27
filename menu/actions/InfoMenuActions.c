/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#include "InfoMenuActions.h"
#include "BootEEPROM.h"
#include "FlashUi.h"
#include "MenuActions.h"
#include "boot.h"
#include "i2c.h"
#include "lib/LPCMod/BootLPCMod.h"
#include "lib/LPCMod/xblastDebug.h"
#include "lib/cromwell/cromString.h"
#include "lib/time/timeManagement.h"
#include "string.h"
#include "video.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/settings/xblastSettingsChangeTracker.h"
#include "xblast/settings/xblastSettingsImportExport.h"
#include <stddef.h>

static void printInfoLabel(const char *label) {
    VIDEO_ATTR = 0xffc8c8c8;
    printk("\n           %s: ", label);
    VIDEO_ATTR = 0xffc8c800;
}

void ShowXbox(void *whatever) {
    unsigned int smcChar;

    UiHeader("Xbox");

    printInfoLabel("MCPX revision");
    printk("0x%02X", getMCPXRevision());

    printInfoLabel("GPU revision");
    printk("0x%02X", getGPURevision());

    printInfoLabel("SMC version");
    WriteToSMBus(0x10, 0x01, 1, 0); // Reset version string index.
    for (int i = 0; i < 3; i++) {
        ReadfromSMBus(0x10, 0x01, 1, &smcChar);
        printk("%c", (char)smcChar);
    }

    printInfoLabel("Encoder");
    printk("%s", VideoEncoderName());

    printInfoLabel("Cable");
    printk("%s", AvCableName());

    UIFooter();
}

void ShowTemperature(void *whatever) {
    int c, cx;
    int f, fx;
    UiHeader("Temperature");
    I2CGetTemperature(&c, &cx);
    f          = ((9.0 / 5.0) * c) + 32.0;
    fx         = ((9.0 / 5.0) * cx) + 32.0;
    VIDEO_ATTR = 0xffc8c8c8;
    printk("\n           CPU temperature: ");
    VIDEO_ATTR = 0xffc8c800;
    printk("%d°C / %d°F", c, f);
    VIDEO_ATTR = 0xffc8c8c8;
    printk("\n           Board temperature: ");
    VIDEO_ATTR = 0xffc8c800;
    printk("%d°C / %d°F", cx, fx);
    UIFooter();
}

void ShowEeprom(void *whatever) {
    UiHeader("EEPROM");
    BootEepromPrintInfo();
    UIFooter();
}

void ShowFlashChip(void *whatever) {
    UiHeader("Flash device");
    BootShowFlashDevice();
    UIFooter();
}
