// SPDX-License-Identifier: GPL-2.0-or-later

#include "InfoMenuActions.h"
#include "BootEEPROM.h"
#include "BootVideo.h"
#include "FlashUi.h"
#include "MenuActions.h"
#include "cpu.h"
#include "i2c.h"
#include "lib/misc/print.h"
#include "video.h"
#include "xblast/HardwareIdentifier.h"
#include <stddef.h>

static void printInfoLabel(const char* label) {
    textColor = getTheme()->dimText;
    printk("\n%s: ", label);
    textColor = getTheme()->value;
}

// On one line, there's no room for more of them at 480 lines
static void printCPUIdentification(void) {
    uint32_t microcodeRevision = getMicrocodeRevision();

    printInfoLabel("CPUID");
    printk("0x%03X", getCPUSignature());

    textColor = getTheme()->dimText;
    printk("  Platform: ");
    textColor = getTheme()->value;
    printk("0x%02X", getCPUPlatformMask());

    textColor = getTheme()->dimText;
    printk("  Microcode: ");
    textColor = getTheme()->value;
    if (microcodeRevision == 0) {
        printk("none");
    } else {
        printk("0x%X", microcodeRevision);
    }
}

static void printSMCVersion(void) {
    uint8_t character;

    printInfoLabel("SMC version");
    smcWrite(SMC_REG_VERSION, 0); // Start with the first character, every read gives the next one
    for (int i = 0; i < 3; i++) {
        if (smcTryRead(SMC_REG_VERSION, &character)) {
            printk("%c", character);
        } else {
            printk("?");
        }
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

static void printTemperatures(void) {
    int  temperature = 0;
    bool isRead      = I2CGetCPUTemperature(&temperature);

    printTemperature("CPU temperature", isRead, temperature);
    isRead = I2CGetBoardTemperature(&temperature);
    printTemperature("Board temperature", isRead, temperature);
}

static void printEEPROMValues(void) {
    printInfoLabel("Serial");
    printk("%.*s", sizeof(eeprom.SerialNumber), eeprom.SerialNumber); // Has no \0 at the end

    printInfoLabel("MAC");
    for (int i = 0; i < sizeof(eeprom.MACAddress); i++) {
        printk("%02X", eeprom.MACAddress[i]);
    }
}

static void printVideoInfo(void) {
    printInfoLabel("Encoder");
    printk("%s", VideoEncoderName());

    printInfoLabel("Cable");
    printk("%s", AvCableName());

    printInfoLabel("Video Mode");
    printk("%s", getVideoStandardText(*((EEPROM_VideoStandard*)&eeprom.VideoStandard)));
}

void ShowInfo(void* whatever) {
    UiHeader("Xbox information");

    printEEPROMValues();
    printk("\n");

    printCPUIdentification();
    printInfoLabel("GPU revision");
    printk("0x%02X", getGPURevision());
    printInfoLabel("MCPX revision");
    printk("0x%02X", getMCPXRevision());
    printSMCVersion();
    printVideoInfo();
    printk("\n");

    printTemperatures();
    printk("\n");

    BootShowFlashDevice();

    UIFooter();
}
