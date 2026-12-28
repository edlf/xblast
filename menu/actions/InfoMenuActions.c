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

static void printTemperature(const char *label, bool isRead, int temperature) {
    printInfoLabel(label);
    if (isRead) {
        printk("%d°C / %d°F", temperature, (int)(((9.0 / 5.0) * temperature) + 32.0));
    } else {
        printk("unknown");
    }
}

void ShowInfo(void *whatever) {
    unsigned int smcChar;
    int          temperature = 0;
    bool         isRead;
    char         serial[sizeof(eeprom.SerialNumber) + 1];

    UiHeader("Xbox information");

    memcpy(serial, eeprom.SerialNumber, sizeof(eeprom.SerialNumber)); // Not terminated
    serial[sizeof(eeprom.SerialNumber)] = '\0';
    printInfoLabel("Serial");
    printk("%s", serial);

    printInfoLabel("MAC");
    printk("%02X%02X%02X%02X%02X%02X",
           eeprom.MACAddress[0], eeprom.MACAddress[1], eeprom.MACAddress[2],
           eeprom.MACAddress[3], eeprom.MACAddress[4], eeprom.MACAddress[5]);
    printk("\n");

    printInfoLabel("GPU revision");
    printk("0x%02X", getGPURevision());

    printInfoLabel("MCPX revision");
    printk("0x%02X", getMCPXRevision());

    printInfoLabel("SMC version");
    WriteToSMBus(0x10, 0x01, 1, 0); // Reset version string index.
    for (int i = 0; i < 3; i++) {
        if (ReadfromSMBus(0x10, 0x01, 1, &smcChar) != ERR_SUCCESS) {
            smcChar = '?';
        }
        printk("%c", (char)smcChar);
    }

    printInfoLabel("Encoder");
    printk("%s", VideoEncoderName());

    printInfoLabel("Cable");
    printk("%s", AvCableName());

    printInfoLabel("Video Mode");
    printk("%s", getVideoStandardText(*((EEPROM_VideoStandard *)&eeprom.VideoStandard)));
    printk("\n");

    isRead = I2CGetCPUTemperature(&temperature);
    printTemperature("CPU temperature", isRead, temperature);
    isRead = I2CGetBoardTemperature(&temperature);
    printTemperature("Board temperature", isRead, temperature);
    printk("\n");

    BootShowFlashDevice();

    UIFooter();
}
