// SPDX-License-Identifier: GPL-2.0-or-later

#include "InfoMenuActions.h"
#include "BootEEPROM.h"
#include "BootVideo.h"
#include "FlashUi.h"
#include "MenuActions.h"
#include "cpu.h"
#include "i2c.h"
#include "lib/cromwell/cromString.h"
#include "string.h"
#include "video.h"
#include "xblast/HardwareIdentifier.h"
#include <stddef.h>

static void printInfoLabel(const char* label) {
    VIDEO_ATTR = COLOR_GRAY;
    printk("\n           %s: ", label);
    VIDEO_ATTR = COLOR_DARK_YELLOW;
}

// On one line, there's no room for more of them at 480 lines
static void printCPUIdentification(void) {
    uint32_t microcodeRevision = getMicrocodeRevision();

    printInfoLabel("CPUID");
    printk("0x%03X", getCPUSignature());

    VIDEO_ATTR = COLOR_GRAY;
    printk("  Platform: ");
    VIDEO_ATTR = COLOR_DARK_YELLOW;
    printk("0x%02X", getCPUPlatformMask());

    VIDEO_ATTR = COLOR_GRAY;
    printk("  Microcode: ");
    VIDEO_ATTR = COLOR_DARK_YELLOW;
    if (microcodeRevision == 0) {
        printk("none");
    } else {
        printk("0x%X", microcodeRevision);
    }
}

static void printTemperature(const char* label, bool isRead, int temperature) {
    printInfoLabel(label);
    if (isRead) {
        printk("%d°C / %d°F", temperature, (int)(((9.0 / 5.0) * temperature) + 32.0));
    } else {
        printk("unknown");
    }
}

void ShowInfo(void* whatever) {
    uint8_t smcChar;
    int     temperature = 0;
    bool    isRead;
    char    serial[sizeof(eeprom.SerialNumber) + 1];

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

    printCPUIdentification();

    printInfoLabel("GPU revision");
    printk("0x%02X", getGPURevision());

    printInfoLabel("MCPX revision");
    printk("0x%02X", getMCPXRevision());

    printInfoLabel("SMC version");
    smcWrite(SMC_REG_VERSION, 0); // Reset version string index.
    for (int i = 0; i < 3; i++) {
        if (!smcTryRead(SMC_REG_VERSION, &smcChar)) {
            smcChar = '?';
        }
        printk("%c", (char)smcChar);
    }

    printInfoLabel("Encoder");
    printk("%s", VideoEncoderName());

    printInfoLabel("Cable");
    printk("%s", AvCableName());

    printInfoLabel("Video Mode");
    printk("%s", getVideoStandardText(*((EEPROM_VideoStandard*)&eeprom.VideoStandard)));
    printk("\n");

    isRead = I2CGetCPUTemperature(&temperature);
    printTemperature("CPU temperature", isRead, temperature);
    isRead = I2CGetBoardTemperature(&temperature);
    printTemperature("Board temperature", isRead, temperature);
    printk("\n");

    BootShowFlashDevice();

    UIFooter();
}
