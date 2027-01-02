// SPDX-License-Identifier: GPL-2.0-or-later

#include "BiosIdentifier.h"
#include "BootFATX.h"
#include "DeveloperMenuActions.h"
#include "FlashDriver.h"
#include "FlashLowLevel.h"
#include "FlashMenuActions.h"
#include "FlashUi.h"
#include "LEDMenuActions.h"
#include "MenuActions.h"
#include "MenuInits.h"
#include "ModchipMenuActions.h"
#include "config.h"
#include "fakeFlash.h"
#include "fakes.h"
#include "flashImage.h"
#include "lib/misc/crc32.h"
#include "md5.h"
#include "string.h"
#include "tests.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/modchip/ModchipBanks.h"
#include "xblast/modchip/ModchipControl.h"
#include "xblast/modchip/Modxo.h"
#include "xblast/modchip/PrometheOS.h"
#include "xblast/modchip/UserBanks.h"
#include "xblast/modchip/Xenium.h"
#include "xblast/settings/xblastSettings.h"
#include "xblast/settings/xblastSettingsImportExport.h"
#include <stdlib.h>

#define KB 1024

void           __real_FlashFileFromBuffer(const uint8_t* buffer, uint32_t size, bool askConfirm);

static uint8_t before[XENIUM_FLASH_SIZE];

// Register value of each user bank, and what it covers
static const struct {
    FlashBank bank;
    uint8_t   value;
    uint32_t  start, size;
} banks[] = {
    {FlashBank_Xenium256Bank1, 3, 0x000000,  256 * KB},
    {FlashBank_Xenium256Bank2, 4, 0x040000,  256 * KB},
    {FlashBank_Xenium256Bank3, 5, 0x080000,  256 * KB},
    {FlashBank_Xenium256Bank4, 6, 0x0C0000,  256 * KB},
    {FlashBank_Xenium512Bank1, 7, 0x000000,  512 * KB},
    {FlashBank_Xenium512Bank2, 8, 0x080000,  512 * KB},
    { FlashBank_Xenium1MBBank, 9, 0x000000, 1024 * KB},
};
#define BANK_COUNT (sizeof(banks) / sizeof(banks[0]))

// Goes through the real detection
static void startXenium(uint8_t bootBank, bool isXBE) {
    resetXbox(NO_MODCHIP, isXBE);
    resetXeniumFlash(bootBank);
    Flash_Init();
    identifyModchipHardware();
    CHECK(isXenium() && xeniumBank == bootBank && ReadFromIO(XENIUM_CONTROL) == (0x80 | bootBank));

    populateSettingsStructWithDefault(&xblastSettings);
    memcpy(&savedSettings, &xblastSettings, sizeof(xblastSettings));
}

static FlashErrorcodes flashBank(FlashBank bank, uint32_t size) {
    memcpy(before, flashMemory, sizeof(before));
    switchOSBank(bank);
    Flash_startWritingUserBank(image, size, bank);
    return finishFlash();
}

// Nothing changed out of this range
static bool isOnlyChange(uint32_t start, uint32_t size) {
    return memcmp(flashMemory, before, start) == 0 &&
           memcmp(&flashMemory[start + size], &before[start + size], XENIUM_FLASH_SIZE - start - size) == 0;
}

static void testDetection(void) {
    startTest("Xenium: detection");
    startXenium(1, false);
    CHECK(strcmp(getModchipName(), "Xenium") == 0);
    CHECK(flashDevice.type.size == XENIUM_FLASH_SIZE);
    CHECK(isXBlastCompatible() == false && isLCDSupported() == false && isXecuter3() == false);

    // Doesn't answer to the commands of other chips
    FlashLowLevel_SetByteMode(false);
    CHECK(FlashLowLevel_ReadDevice() == false);

    resetXbox(NO_MODCHIP, false);
    resetFlash();
    CHECK(Xenium_isDetected() == false);
}

static void restart(void) {
    Flash_Init();
    setModchip(NO_MODCHIP, false);
    identifyModchipHardware();
}

static void testBankRegister(void) {
    startTest("Xenium: detection with the bank register");
    for (int bank = 1; bank <= 10; bank++) {
        startXenium(bank, false); // Checks that the bank is the same after
        flash.isRecoverySticky = true;
        restart();
        CHECK(isXenium() && xeniumBank == bank && Xenium_getStartBank() == (XENIUM_BANK_FLAG | bank));
    }

    // Something else that returns 0x55
    startXenium(4, false);
    flash.isBankStuck = true;
    restart();
    CHECK(isXenium() == false && xeniumBank == 4);

    startTest("Xenium: the same flash chip from Macronix");
    startXenium(1, false);
    flash.hasMacronixChip = true;
    restart();
    CHECK(isXenium() && flashDevice.type.manufacturerId == 0xC2 && areSettingsInFlash() && xeniumBank == 1);
    CHECK(flashBank(FlashBank_Xenium256Bank2, 256 * KB) == FlashErrorcodes_NoError && isOnlyChange(0x40000, 256 * KB));
    CHECK(memcmp(&flashMemory[0x40000], image, 256 * KB) == 0);

    startTest("Xenium: an unknown flash chip is never written");
    startXenium(1, false);
    flash.hasOtherChip = true;
    restart();
    CHECK(isXenium() && hasUserBanks() && areSettingsInFlash() == false && xeniumBank == 1);
    CHECK(flashBank(FlashBank_Xenium256Bank2, 256 * KB) != FlashErrorcodes_NoError && isOnlyChange(0, 0));
    for (int i = 0; i < BANK_COUNT; i++) {
        Xenium_selectBank(banks[i].bank);
        CHECK(xeniumBank == banks[i].value && canWriteBank(banks[i].bank) == false);
    }
    startXenium(1, false); // The usual one again
    CHECK(areSettingsInFlash());
}

// XBlast OS in the main bank, with this choice in its settings
static void startWithChoice(uint8_t choice) {
    makeOSImage();
    startXenium(1, false);
    xblastSettings.OSsettings.modchip = choice;
    Flash_startWritingOS(image, 256 * KB, FlashBank_OSBank, false);
    CHECK(finishFlash() == FlashErrorcodes_NoError);
}

static void testModchipChoice(void) {
    startTest("Xenium: picked by the user, and saved in flash");
    startWithChoice(ModchipChoice_Auto);
    flash.hasOtherLED = true;
    restart();
    CHECK(isXenium() == false && xeniumBank == 1);

    startWithChoice(ModchipChoice_Xenium);
    flash.hasOtherLED = true;
    restart();
    CHECK(isXenium() && xeniumBank == 1 && isModchipChoiceUsed(ModchipChoice_Xenium));
    CHECK(bootReadXBlastOSSettings() && xblastSettings.OSsettings.modchip == ModchipChoice_Xenium && areSettingsInFlash());
    CHECK(useModchipChoice(xblastSettings.OSsettings.modchip) == false && isXenium());
    CHECK(flashBank(FlashBank_Xenium256Bank2, 256 * KB) == FlashErrorcodes_NoError && isOnlyChange(0x40000, 256 * KB));

    // Changed in the menu
    xblastSettings.OSsettings.modchip = ModchipChoice_Auto;
    Flash_startSavingSettings();
    CHECK(finishFlash() == FlashErrorcodes_NoError);
    restart();
    CHECK(isXenium() == false && getTriedModchipChoice() == ModchipChoice_Auto);

    // The choice can be read, even if the other settings can't be used
    startWithChoice(ModchipChoice_Xenium);
    flash.hasOtherLED  = true;
    flash.hasOtherChip = true;
    restart();
    CHECK(isXenium() && bootReadXBlastOSSettings() && xblastSettings.OSsettings.modchip == ModchipChoice_Xenium);
    CHECK(savedSettings.OSsettings.modchip == ModchipChoice_Xenium && useModchipChoice(xblastSettings.OSsettings.modchip) == false && isXenium());

    startTest("Xenium: another choice isn't used, it would write to the wrong bank");
    for (int choice = 0; choice < ModchipChoice_COUNT; choice++) {
        startWithChoice(choice);
        restart();
        CHECK(isXenium() && xeniumBank == 1 && bootReadXBlastOSSettings());
        CHECK(useModchipChoice(xblastSettings.OSsettings.modchip) == false && isXenium() && getTriedModchipChoice() == choice);
        CHECK(isModchipChoiceUsed(choice) == (choice == ModchipChoice_Auto || choice == ModchipChoice_Xenium));
    }

    startTest("Xenium: picked in xblast.cfg");
    startXenium(4, false);
    flash.hasOtherLED = true;
    restart();
    CHECK(isXenium() == false && useModchipChoice(ModchipChoice_Auto) == false);
    CHECK(useModchipChoice(ModchipChoice_Xenium) && isXenium() && xeniumBank == 4);
    CHECK(useModchipChoice(ModchipChoice_Xenium) == false && isXenium());
    CHECK(useModchipChoice(ModchipChoice_SmartXX3) && isXenium() == false && isModchipChoiceUsed(ModchipChoice_SmartXX3));

    // It isn't there. Nothing is written to its registers, the fake ones would fail.
    resetXbox(NO_MODCHIP, false);
    resetFlash();
    restart();
    useModchipChoice(ModchipChoice_Xenium);
    CHECK(hasUserBanks() == false && isModchipChoiceUsed(ModchipChoice_Xenium) == false);
    useModchipChoice(ModchipChoice_Modxo);
    CHECK(hasUserBanks() == false && isModchipChoiceUsed(ModchipChoice_Modxo) == false);
}

static void testUserBank(void) {
    startTest("Xenium: the user bank XBlast OS was started from");
    for (int value = 1; value <= 10; value++) {
        const UserBank* expected = getXeniumBank(XENIUM_BANK_FLAG | value);

        startXenium(value, false);
        CHECK(getStartUserBank() == expected && (expected != NULL) == (value >= 2 && value <= 9));
        Xenium_selectBank(FlashBank_Xenium1MBBank); // It's not about the selected one
        CHECK(getStartUserBank() == expected);
        CHECK(isUserBank(XENIUM_BANK_FLAG | value) == (value >= 2 && value <= 9));
        startXenium(value, true);
        CHECK(getStartUserBank() == NULL && isUserBank(XENIUM_BANK_FLAG | value) == (value >= 3 && value <= 9));
    }
    CHECK(isUserBank(FlashBank_OSBank) == false && isUserBank(FlashBank_FullTSOPBank) == false && isUserBank(FlashBank_NoBank) == false);
    CHECK(isUserBank(MODXO_256KB_BANK(1)) == false); // Not of this modchip
}

static void testFlashBanks(void) {
    startTest("Xenium: flashing each bank, without changing anything else");
    makeOSImage();
    for (int i = 0; i < BANK_COUNT; i++) {
        startXenium(1, false);
        flashEraseCount = 0;
        CHECK(flashBank(banks[i].bank, 256 * KB) == FlashErrorcodes_NoError);
        for (uint32_t done = 0; done < banks[i].size; done += 256 * KB) {
            CHECK(memcmp(&flashMemory[banks[i].start + done], image, 256 * KB) == 0);
        }
        CHECK(isOnlyChange(banks[i].start, banks[i].size));
        CHECK(flashEraseCount == banks[i].size / (64 * KB));
        CHECK(xeniumBank == 1); // Back to the one we were started from
        if (banks[i].size < 1024 * KB) {
            CHECK(flashBank(banks[i].bank, banks[i].size * 2) == FlashErrorcodes_FileSizeError);
        }
    }
}

static void testProtection(void) {
    static const FlashBank others[] = {FlashBank_NoBank, FlashBank_FullTSOPBank, FlashBank_SplitTSOP0Bank, FlashBank_512Bank, FlashBank_256Bank,
                                       XENIUM_BANK_FLAG | 0x1, XENIUM_BANK_FLAG | 0x2, XENIUM_BANK_FLAG | 0xA, XENIUM_BANK_FLAG | 0xF};

    startTest("Xenium: XeniumOS, recovery and XBlast OS are never overwritten");
    makeOSImage();
    for (uint8_t bootBank = 1; bootBank <= 10; bootBank++) {
        startXenium(bootBank, false);
        for (int i = 0; i < sizeof(others) / sizeof(others[0]); i++) {
            if (bootBank == 1 && others[i] == FlashBank_Xenium512Bank3) {
                continue; // The only case where XeniumOS is gone
            }
            CHECK(flashBank(others[i], 256 * KB) == FlashErrorcodes_WriteProtect);
            CHECK(isOnlyChange(0, 0) && xeniumBank == bootBank);
        }

        // The bank of a BIOS that started the XBE
        startXenium(bootBank, true);
        CHECK(flashBank(FlashBank_OSBank, 256 * KB) == FlashErrorcodes_WriteProtect);
        Flash_startWritingOS(image, 256 * KB, FlashBank_OSBank, false);
        CHECK(finishFlash() == FlashErrorcodes_WriteProtect);
        Flash_startSavingSettings();
        CHECK(finishFlash() == FlashErrorcodes_WriteProtect);
        xblastSettings.OSsettings.fanSpeed = 50;
        CHECK(SaveXBlastOSSettings()); // Nowhere to save, but it doesn't prevent booting
        CHECK(isOnlyChange(0, 0));
    }

    // The banks that share a part of ours
    startXenium(5, false);
    for (int i = 0; i < BANK_COUNT; i++) {
        const bool isShared = banks[i].start < 0x0C0000 && banks[i].start + banks[i].size > 0x080000;

        CHECK(Xenium_isUsedByOS(banks[i].bank) == isShared);
        CHECK(flashBank(banks[i].bank, 256 * KB) == (isShared ? FlashErrorcodes_WriteProtect : FlashErrorcodes_NoError));
        CHECK(memcmp(&flashMemory[0x080000], &before[0x080000], 256 * KB) == 0);
    }

    // The bank to flash wasn't selected
    startXenium(1, false);
    memcpy(before, flashMemory, sizeof(before));
    Flash_startWritingUserBank(image, 256 * KB, FlashBank_Xenium256Bank1);
    CHECK(finishFlash() == FlashErrorcodes_WriteProtect);
    CHECK(isOnlyChange(0, 0));

    // The whole chip can't be erased, even if nothing else works
    startXenium(1, false);
    flash.sectorErase = false;
    CHECK(flashBank(FlashBank_Xenium1MBBank, 256 * KB) == FlashErrorcodes_FailedErase);
    FlashLowLevel_EraseChip();
    CHECK(isOnlyChange(0, 0));
}

static void testOSBank(void) {
    static const uint8_t  bootBanks[] = {1, 2, 3, 4, 5, 6, 7, 8, 9};
    static const uint32_t starts[]    = {0x180000, 0x100000, 0, 0x040000, 0x080000, 0x0C0000, 0, 0x080000, 0};
    XBlastSettings        defaults;

    startTest("Xenium: updates, and settings that are never saved in the user banks");
    for (int i = 0; i < sizeof(bootBanks); i++) {
        const uint32_t size       = bootBanks[i] == 9 ? 1024 * KB : bootBanks[i] >= 7 || bootBanks[i] == 2 ? 512 * KB
                                                                                                           : 256 * KB;
        const bool     isUserBank = bootBanks[i] != 1;

        makeOSImage();
        startXenium(bootBanks[i], false);
        CHECK(areSettingsInFlash() == (isUserBank == false));
        memcpy(&defaults, &xblastSettings, sizeof(defaults));
        xblastSettings.OSsettings.fanSpeed = 44;
        memcpy(before, flashMemory, sizeof(before));
        Flash_startWritingOS(image, 256 * KB, FlashBank_OSBank, false);
        CHECK(finishFlash() == FlashErrorcodes_NoError);
        // All the copies are updated, the console starts from the last one
        for (uint32_t done = 0; done < size; done += 256 * KB) {
            CHECK(memcmp(&flashMemory[starts[i] + done], image, isUserBank ? 256 * KB : 150 * KB) == 0);
        }
        CHECK(isOnlyChange(starts[i], size));
        xblastSettings.OSsettings.fanSpeed = 0;
        CHECK(bootReadXBlastOSSettings() && xblastSettings.OSsettings.fanSpeed == (isUserBank ? defaults.OSsettings.fanSpeed : 44));

        memcpy(before, flashMemory, sizeof(before));
        flashEraseCount                    = 0;
        xblastSettings.OSsettings.fanSpeed = 61;
        CHECK(SaveXBlastOSSettings()); // Doesn't prevent booting
        if (isUserBank) {
            CHECK(isOnlyChange(0, 0) && flashEraseCount == 0);
            Flash_startSavingSettings();
            CHECK(finishFlash() == FlashErrorcodes_WriteProtect);
            CHECK(isOnlyChange(0, 0) && flashEraseCount == 0);
        } else {
            CHECK(isOnlyChange(starts[i] + 192 * KB, 64 * KB) && flashEraseCount == 1);
            xblastSettings.OSsettings.fanSpeed = 0;
            CHECK(bootReadXBlastOSSettings() && xblastSettings.OSsettings.fanSpeed == 61);
        }
    }

    // Left there by an older version
    makeOSImage();
    startXenium(1, false);
    xblastSettings.OSsettings.fanSpeed = 44;
    Flash_startWritingOS(image, 256 * KB, FlashBank_OSBank, false);
    CHECK(finishFlash() == FlashErrorcodes_NoError);
    memcpy(image, &flashMemory[0x180000], 256 * KB);
    startXenium(3, false);
    memcpy(flashMemory, image, 256 * KB);
    memcpy(&defaults, &xblastSettings, sizeof(defaults));
    CHECK(bootReadXBlastOSSettings() && memcmp(&xblastSettings, &defaults, sizeof(defaults)) == 0);
    CHECK(memcmp(&savedSettings, &defaults, sizeof(defaults)) == 0 && Flash_getProgress().currentFlashOp == FlashOp_Idle);
}

static void testRegisters(void) {
    startTest("Xenium: bank to boot and LED");
    for (int i = 0; i < BANK_COUNT; i++) {
        startXenium(1, false);
        Xenium_selectBootBank(banks[i].bank);
        CHECK(xeniumBank == banks[i].value);
    }
    startXenium(4, false);
    Xenium_selectBootBank(FlashBank_NoBank);
    CHECK(xeniumBank == 4);
    Xenium_selectBootBank(FlashBank_Xenium512Bank2);
    Xenium_selectBootBank(FlashBank_OSBank);
    CHECK(xeniumBank == 4);
    Xenium_selectBootBank(FlashBank_FullTSOPBank);
    CHECK(xeniumBank == 0);
    xeniumBank = 4;
    Xenium_selectBootBank(OSKILLMOD); // For the other modchips on a 1.6
    CHECK(xeniumBank == 0);

    Xenium_setLED(LED_RED);
    CHECK(xeniumLED == 1);
    Xenium_setLED(LED_GREEN);
    CHECK(xeniumLED == 2);
    Xenium_setLED(LED_ORANGE);
    CHECK(xeniumLED == 3);
    Xenium_setLED(LED_OFF);
    CHECK(xeniumLED == 0);
}

static void testXeniumMenus(void) {
    char text[MENUCAPTIONSIZE + 1];

    startTest("Xenium: menus");
    startXenium(1, false);
    SELECT("Flash menu", ResetDrawChildTextMenu(TextMenuInit()));
    CHECK(contains(menusShown, "<Select Xenium flash bank>256KB bank 1;256KB bank 2;256KB bank 3;256KB bank 4;512KB bank 1;512KB bank 2;1MB bank;512KB bank 3;Main bank, in use;Recovery bank;"));
    CHECK(contains(menusShown, "Boot settings;") && contains(menusShown, "LCD settings;") == false);
    SELECT("Flash menu|512KB bank 2", ResetDrawChildTextMenu(TextMenuInit()));
    CHECK(contains(menusShown, "<Flash menu : 512KB bank 2>") && currentFlashBank == FlashBank_Xenium512Bank2);
    SELECT("Boot settings", ResetDrawChildTextMenu(TextMenuInit()));
    CHECK(contains(menusShown, "Quickboot ;Power button boot ;Eject button boot ;Hide TSOP boot icon ;TSOP BIOS name;Reset all settings;"));

    // Settings can't be saved in a user bank
    SELECT("Diagnostics|EEPROM", ResetDrawChildTextMenu(TextMenuInit()));
    CHECK(contains(menusShown, "Save EEPROM to modchip;"));
    startXenium(3, false);
    SELECT("Diagnostics|EEPROM", ResetDrawChildTextMenu(TextMenuInit()));
    CHECK(contains(menusShown, "Boot settings") == false);
    CHECK(contains(menusShown, "<EEPROM>Edit EEPROM content;"));
    SELECT("Scripts", ResetDrawChildTextMenu(TextMenuInit()));
    CHECK(contains(menusShown, "<Scripts>") && contains(menusShown, "Save script to flash") == false && contains(menusShown, "Enable Boot script") == false);

    // Only what can be flashed
    startXenium(5, false);
    SELECT("Flash menu", ResetDrawChildTextMenu(TextMenuInit()));
    CHECK(contains(menusShown, "<Select Xenium flash bank>256KB bank 1;256KB bank 2;256KB bank 3, in use;256KB bank 4;512KB bank 1;Main bank;Recovery bank;"));
    startXenium(5, true);
    SELECT("Flash menu", ResetDrawChildTextMenu(TextMenuInit()));
    CHECK(contains(menusShown, "256KB bank 3;") && contains(menusShown, "1MB bank;Main bank;Recovery bank;") && contains(menusShown, "in use") == false);
    CHECK(contains(menusShown, "Boot settings") == false);
    startXenium(10, false);
    SELECT("Flash menu|Recovery bank, in use", ResetDrawChildTextMenu(TextMenuInit()));
    CHECK(contains(menusShown, "1MB bank;Main bank;Recovery bank, in use;") && contains(menusShown, "<Flash menu : Recovery bank, in use>"));
    CHECK(currentFlashBank == FlashBank_OSBank && contains(menusShown, "Boot settings") == false);
    SELECT("Flash menu|Main bank", ResetDrawChildTextMenu(TextMenuInit()));
    CHECK(currentFlashBank == FlashBank_XeniumMain && contains(menusShown, "<Flash menu : Main bank>") && contains(menusShown, "Erase bank") == false);
    startXenium(2, false);
    SELECT("Flash menu", ResetDrawChildTextMenu(TextMenuInit()));
    CHECK(contains(menusShown, "1MB bank;512KB bank 3, in use;Main bank;Recovery bank;"));

    // Quickboot
    startXenium(1, false);
    UserBanks_scan();
    CHECK(xblastSettings.OSsettings.activeBank == BNKOS && xblastSettings.OSsettings.altBank == BNKOS);
    for (int i = 0; i < BANK_COUNT; i++) {
        incrementActiveBank(text);
        CHECK(xblastSettings.OSsettings.activeBank == banks[i].bank && strcmp(text, xeniumBanks[i].name) == 0);
        CHECK(strcmp(getLCDBankName(banks[i].bank), xeniumBanks[i].name) == 0);
    }
    incrementActiveBank(text);
    CHECK(xblastSettings.OSsettings.activeBank == FlashBank_Xenium512Bank3 && strcmp(text, "512KB bank 3") == 0);
    incrementActiveBank(text);
    CHECK(xblastSettings.OSsettings.activeBank == BNKFULLTSOP);
    incrementActiveBank(text);
    CHECK(xblastSettings.OSsettings.activeBank == BNKOS);
    decrementActiveBank(text);
    decrementActiveBank(text);
    CHECK(xblastSettings.OSsettings.activeBank == FlashBank_Xenium512Bank3);
    startXenium(5, false);
    for (int i = 0; i < 3; i++) {
        incrementAltBank(text);
    }
    CHECK(xblastSettings.OSsettings.altBank == FlashBank_Xenium256Bank4); // Not ours
}

static void testScreen(void) {
    startTest("Xenium: flashing from the menu, and dumps");
    startXenium(1, false);
    makeOSImage();
    memcpy(before, flashMemory, sizeof(before));
    currentFlashBank = FlashBank_Xenium256Bank2;
    clearScreen();
    __real_FlashFileFromBuffer(image, 256 * KB, true);
    CHECK(contains(screen, "Confirm flash 256KB bank 2?") && contains(screen, "Flashing successful"));
    CHECK(memcmp(&flashMemory[0x040000], image, 256 * KB) == 0 && isOnlyChange(0x040000, 256 * KB));

    memcpy(before, flashMemory, sizeof(before));
    currentFlashBank = FlashBank_NoBank;
    __real_FlashFileFromBuffer(image, 256 * KB, true);
    CHECK(contains(screen, "Cannot write to device.") && isOnlyChange(0, 0));

    // In parts as big as the file
    for (int i = 0; i < 256 * KB; i++) {
        image[256 * KB + i] = i * 5;
    }
    currentFlashBank = FlashBank_Xenium1MBBank;
    for (int size = 256 * KB; size <= 1024 * KB; size *= 2) {
        clearScreen();
        __real_FlashFileFromBuffer(image, size, true);
        CHECK(contains(screen, "Flashing successful") && memcmp(flashMemory, image, size) == 0);
        CHECK(contains(screen, "This bank is flashed in 4 parts of 256KB.") == (size == 256 * KB));
        CHECK(contains(screen, "This bank is flashed in 2 parts of 512KB.") == (size == 512 * KB));
        CHECK(contains(screen, " parts of ") == (size != 1024 * KB));
    }

    formatDisk();
    for (int i = 0; i < BANK_COUNT; i++) {
        FlashBank bank = banks[i].bank;
        SELECT("E:|Save in \\XBlast\\bios", dumpBank(&bank));
    }
    FATXPartition* partition = FATXOpenDrive(0, 'E');
    FATXFILEINFO   file;
    CHECK(LoadFATXFile(partition, "\\XBlast\\bios\\512_2_1.bin", &file));
    CHECK(file.fileSize == 512 * KB && memcmp(file.buffer, &flashMemory[0x080000], 512 * KB) == 0);
    free(file.buffer);
    CHECK(LoadFATXFile(partition, "\\XBlast\\bios\\1mb_1.bin", &file));
    CHECK(file.fileSize == 1024 * KB && memcmp(file.buffer, flashMemory, 1024 * KB) == 0);
    free(file.buffer);
    CloseFATXPartition(partition);
}

// Fills the 4 blocks of 256KB. Uppercase: a BIOS starts there, lowercase: rest of a BIOS, '.': empty, '?': starts in another way.
// The same letter gives the same content.
static void fillBlocks(const char* content) {
    for (int block = 0; block < 4; block++) {
        uint8_t* data = &flashMemory[block * 256 * KB];

        if (content[block] == '.') {
            memset(data, 0xFF, 256 * KB);
            continue;
        }
        for (int i = 0; i < 256 * KB; i++) {
            data[i] = (i * 7 + (i >> 8) * content[block]) | 0x40;
        }
        data[1] = 0x55;
        if (content[block] >= 'A' && content[block] <= 'M') { // MCPX values. The first byte depends on the modchip.
            memcpy(data, "\x03\x00\x00\xFF\x08\x00\x00\xFF", 8);
        } else if (content[block] >= 'N' && content[block] <= 'Z') { // Only X-codes
            data[0x80] = 0x04;
            data[0x89] = 0x11;
            data[0x92] = 0x08;
            data[0x9B] = 0xEE;
        }
    }
}

// Register values of the banks that have a BIOS
static bool isKnown(const char* expected) {
    char text[20] = "";

    for (int i = 0; i < BANK_COUNT; i++) {
        if (UserBanks_hasBIOS(banks[i].bank)) {
            sprintf(&text[strlen(text)], "%u", banks[i].value);
        }
    }
    if (strcmp(text, expected) != 0) {
        print("  Got \"%s\" instead of \"%s\"\n", text, expected);
        return false;
    }
    return true;
}

// After checking the flash again
static bool isReported(const char* expected) {
    const uint8_t bank = xeniumBank;

    memcpy(before, flashMemory, sizeof(before));
    UserBanks_scan();
    CHECK(xeniumBank == bank && isOnlyChange(0, 0));
    return isKnown(expected);
}

static bool isNamed(FlashBank bank, const char* expected) {
    const char* name = UserBanks_getName(bank);

    return name != NULL && strcmp(name, expected) == 0;
}

// A digit for each block: how many of them the BIOS uses. The size is the one of the whole settings.
static void savePrometheOS(uint8_t minor, uint32_t size, const char* slots) {
    uint8_t*       data      = &flashMemory[0x1F8000];
    const uint32_t entrySize = minor >= 4 ? 68 : 44;
    uint32_t       state     = 0xFFFFFFFF;

    memset(data, 0xFF, 8 * KB);
    memset(data, 0x00, size);
    data[4] = 1;
    data[5] = minor;
    for (int i = 0; i < 4; i++) {
        data[8 + i * entrySize + 1] = slots[i] - '0';
        sprintf((char*)&data[8 + i * entrySize + (minor >= 4 ? 4 : 2)], "BIOS number %d with a long name", i);
    }
    data[size - 1] = 0x33;
    for (int i = 4; i < size; i++) {
        state = crc32update(state, data[i]);
    }
    state = ~state;
    memcpy(data, &state, 4);
}

static void saveXeniumOS(const char* items) {
    char*    data = (char*)&flashMemory[0x1FC000];
    char*    text = &data[37];
    uint8_t  hash[16];
    uint32_t size;
    MD5_CTX  md5;

    memset(data, 0xFF, 16 * KB);
    sprintf(text, "DefaultBank=0\nConfigVersion=200\nFlashBank1Used=1\n%sFTPEnabled=1\nEepromValid=0\nEeprom=", items);
    size = strlen(text);
    memset(&text[size], '0', 512);
    text[size + 512] = '\n';
    size += 513;
    MD5_Init(&md5);
    MD5_Update(&md5, (uint8_t*)text, size);
    MD5_Final(hash, &md5);
    for (int i = 0; i < 16; i++) {
        sprintf(&data[4 + i * 2], "%02x", hash[i]);
    }
    memcpy(data, &size, 4);
}

static void testBankContent(void) {
    startTest("Xenium: finding the banks that have a BIOS");
    static const struct {
        const char *content, *expected;
    } tests[] = {
        {"....",     ""},
        {"A...",    "3"},
        {".A..",    "4"},
        {"...N",    "6"},
        {"ABCD", "3456"},
        {"NOPQ", "3456"},
        {"Ab..",   "37"}, // Or the rest of an older BIOS, there is no way to tell
        {"..Ab",   "58"},
        {"AbCd", "3578"},
        {"AbC.",  "357"},
        {"ABc.",  "345"},
        {"Abcd",  "379"},
        {"AA..",    "7"}, // Same BIOS twice, to fill the bank
        {"AAB.",   "57"},
        {"AAAA",    "9"},
        {"AbAb",    "9"},
        {"ABAB", "3456"},
        {"abcd",  "379"}, // Unknown BIOS
        {".b..",    "4"},
        {"Bc.d", "3679"},
    };
    for (int i = 0; i < sizeof(tests) / sizeof(tests[0]); i++) {
        for (int isXBE = 0; isXBE <= 1; isXBE++) {
            startXenium(1, isXBE);
            fillBlocks(tests[i].content);
            CHECK(isReported(tests[i].expected));
            CHECK(UserBanks_getName(FlashBank_Xenium256Bank1) == NULL);
        }
    }

    // Never the one we run from
    startXenium(3, false);
    fillBlocks("ABCd");
    CHECK(isReported("458"));
    fillBlocks("AA..");
    CHECK(isReported("4"));
    CHECK(UserBanks_hasBIOS(FlashBank_OSBank) == false && UserBanks_hasBIOS(XENIUM_BANK_FLAG | 2) == false);

    // Can't look while something is being flashed
    startXenium(3, false);
    fillBlocks("A...");
    Flash_cancel();
    UserBanks_scan();
    CHECK(UserBanks_hasBIOS(FlashBank_Xenium256Bank2) && UserBanks_hasBIOS(FlashBank_Xenium256Bank1) == false);
    Flash_finish();
}

static void testFlashedBanks(void) {
    static const struct {
        const char* content;
        FlashBank   bank;
        const char* expected;
    } tests[] = {
        {"....", FlashBank_Xenium256Bank3,    "5"},
        {"....", FlashBank_Xenium512Bank2,    "8"},
        {"ABCD",  FlashBank_Xenium1MBBank,    "9"},
        {"ABCD", FlashBank_Xenium512Bank1,  "567"},
        {"ABCD", FlashBank_Xenium256Bank2, "3456"},
        {"AA..", FlashBank_Xenium256Bank1,   "34"}, // The copy is still there
        {"AAAA", FlashBank_Xenium512Bank2,   "78"},
    };

    startTest("Xenium: banks flashed since they were checked");
    makeOSImage();
    memcpy(image, "\x09\x00\x00\xFF\x08\x00\x00\xFF", 8); // As a real BIOS
    for (int i = 0; i < sizeof(tests) / sizeof(tests[0]); i++) {
        startXenium(1, false);
        fillBlocks(tests[i].content);
        UserBanks_scan();
        CHECK(flashBank(tests[i].bank, 256 * KB) == FlashErrorcodes_NoError);
        CHECK(isKnown(tests[i].expected));
        CHECK(isReported(tests[i].expected)); // Same thing once restarted
    }

    // The old names are gone, not the other ones
    startXenium(1, false);
    fillBlocks("AbCD");
    savePrometheOS(6, 1553, "2011");
    UserBanks_scan();
    CHECK(flashBank(FlashBank_Xenium256Bank3, 256 * KB) == FlashErrorcodes_NoError);
    CHECK(isKnown("567") && isNamed(FlashBank_Xenium256Bank3, "BIOS"));
    CHECK(isNamed(FlashBank_Xenium512Bank1, "BIOS number 0 with a") && isNamed(FlashBank_Xenium256Bank4, "BIOS number 3 with a"));
    CHECK(flashBank(FlashBank_Xenium256Bank1, 256 * KB) == FlashErrorcodes_NoError);
    CHECK(UserBanks_hasBIOS(FlashBank_Xenium256Bank1) && UserBanks_getName(FlashBank_Xenium512Bank1) == NULL);

    // Refused, nothing was flashed
    CHECK(flashBank(FlashBank_NoBank, 256 * KB) != FlashErrorcodes_NoError);
    CHECK(UserBanks_hasBIOS(FlashBank_Xenium256Bank1) && isNamed(FlashBank_Xenium256Bank4, "BIOS number 3 with a"));
}

static void eraseFromMenu(FlashBank bank) {
    memcpy(before, flashMemory, sizeof(before));
    clearScreen();
    eraseBank(&bank);
    CHECK(xeniumBank == 1 || xeniumBank == 3);
}

static bool isErased(uint32_t start, uint32_t size) {
    for (uint32_t i = 0; i < size; i++) {
        if (flashMemory[start + i] != 0xFF) {
            return false;
        }
    }
    return true;
}

static void testErase(void) {
    startTest("Xenium: erasing each bank, without changing anything else");
    for (int i = 0; i < BANK_COUNT; i++) {
        startXenium(1, false);
        fillBlocks("ABCD");
        UserBanks_scan();
        eraseFromMenu(banks[i].bank);
        CHECK(contains(screen, "Erasing successful") && contains(screen, "Flashing") == false);
        CHECK(isErased(banks[i].start, banks[i].size) && isOnlyChange(banks[i].start, banks[i].size));
        CHECK(UserBanks_hasBIOS(banks[i].bank) == false);

        // Nothing left to erase
        flashEraseCount = 0;
        eraseFromMenu(banks[i].bank);
        CHECK(contains(screen, "Erasing successful") && flashEraseCount == 0 && isOnlyChange(0, 0));
    }

    static const struct {
        const char* content;
        FlashBank   bank;
        const char* expected;
    } tests[] = {
        {"ABCD", FlashBank_Xenium256Bank2, "356"},
        {"ABCD", FlashBank_Xenium512Bank2,  "34"},
        {"AbC.", FlashBank_Xenium512Bank1,   "5"},
        {"AbC.", FlashBank_Xenium256Bank2,  "35"}, // What is left of the first one
        {"AAAA", FlashBank_Xenium512Bank1,   "8"},
        {"AB..",  FlashBank_Xenium1MBBank,    ""},
    };
    for (int i = 0; i < sizeof(tests) / sizeof(tests[0]); i++) {
        startXenium(1, false);
        fillBlocks(tests[i].content);
        UserBanks_scan();
        eraseFromMenu(tests[i].bank);
        CHECK(isKnown(tests[i].expected));
        CHECK(isReported(tests[i].expected)); // Same thing once restarted
    }

    // The bank of the power button is trusted, but not once it's empty. The setting is still there after a restart.
    for (int isXBE = 0; isXBE <= 1; isXBE++) {
        startXenium(1, isXBE);
        fillBlocks("ABcd");
        UserBanks_scan();
        CHECK(UserBanks_isInMenu(FlashBank_Xenium256Bank3) && UserBanks_isInMenu(FlashBank_Xenium256Bank4) == false);
        xblastSettings.OSsettings.activeBank = FlashBank_Xenium256Bank4;
        CHECK(UserBanks_isInMenu(FlashBank_Xenium256Bank4) && UserBanks_hasBIOS(FlashBank_Xenium256Bank4) == false);
        xblastSettings.OSsettings.activeBank = FlashBank_Xenium512Bank2;
        CHECK(UserBanks_isInMenu(FlashBank_Xenium512Bank2) && UserBanks_isInMenu(FlashBank_Xenium256Bank4) == false);
        eraseFromMenu(FlashBank_Xenium512Bank2);
        for (int restart = 0; restart <= 1; restart++) {
            for (int i = 0; i < BANK_COUNT; i++) {
                CHECK(UserBanks_isInMenu(banks[i].bank) == (banks[i].value == 3 || banks[i].value == 4));
            }
            UserBanks_scan();
        }
        // Only one half
        fillBlocks("ABCd");
        eraseFromMenu(FlashBank_Xenium256Bank4);
        CHECK(UserBanks_isInMenu(FlashBank_Xenium512Bank2) == false);
        UserBanks_scan();
        CHECK(UserBanks_isInMenu(FlashBank_Xenium512Bank2) == false && UserBanks_isInMenu(FlashBank_Xenium256Bank3));
    }

#ifdef DEV_FEATURES
    startXenium(1, true);
    fillBlocks("Ab..");
    flashMemory[0x0C1234] = 0x12;
    UserBanks_scan();
    memcpy(before, flashMemory, sizeof(before));
    clearScreen();
    UserBanks_print();
    CHECK(contains(screen, "Checked:1  Power button:87  XBE:1") && contains(screen, "3 empty  1MB:0  256KB:0\n"));
    CHECK(contains(screen, "1MB:1 @01234=12  256KB:1 @01234=12\n") && contains(screen, "512KB bank 2: menu:0 BIOS:0 list:0 in use:0"));
    CHECK(xeniumBank == 1 && isOnlyChange(0, 0));
#endif

    // What the question says
    startXenium(1, false);
    fillBlocks("AbCD");
    savePrometheOS(6, 1553, "2011");
    UserBanks_scan();
    xblastSettings.OSsettings.activeBank = FlashBank_Xenium512Bank1;
    xblastSettings.OSsettings.altBank    = FlashBank_Xenium256Bank3;
    isDialogRefused                      = true;
    eraseFromMenu(FlashBank_Xenium256Bank2);
    CHECK(contains(screen, "Erase 256KB bank 2?\n\2Also erases 512KB bank 1!\n\2Power button boot uses it!"));
    CHECK(contains(screen, "Eject") == false && contains(screen, "256KB bank 1") == false);
    CHECK(contains(screen, "Erasing") == false && isOnlyChange(0, 0) && isKnown("567"));
    eraseFromMenu(FlashBank_Xenium256Bank3);
    CHECK(contains(screen, "Erase 256KB bank 3?\n\2Eject button boot uses it!") && isOnlyChange(0, 0));
    eraseFromMenu(FlashBank_Xenium256Bank4);
    CHECK(contains(screen, "Erase 256KB bank 4?") && contains(screen, "!") == false && isOnlyChange(0, 0));
    isDialogRefused = false;
    eraseFromMenu(FlashBank_Xenium256Bank4);
    CHECK(isKnown("57") && isNamed(FlashBank_Xenium512Bank1, "BIOS number 0 with a"));
    CHECK(UserBanks_getName(FlashBank_Xenium256Bank4) == NULL);

    // Never the one we run from, or what isn't a user bank
    startXenium(3, false);
    fillBlocks("ABCD");
    static const FlashBank refused[] = {FlashBank_Xenium256Bank1, FlashBank_Xenium512Bank1, FlashBank_Xenium1MBBank, FlashBank_OSBank,
                                        FlashBank_NoBank, FlashBank_FullTSOPBank, FlashBank_512Bank, FlashBank_256Bank, XENIUM_BANK_FLAG | 1, XENIUM_BANK_FLAG | 2, XENIUM_BANK_FLAG | 10};
    for (int i = 0; i < sizeof(refused) / sizeof(refused[0]); i++) {
        eraseFromMenu(refused[i]);
        CHECK(screen[0] == '\0' && isOnlyChange(0, 0));
        switchOSBank(refused[i]);
        Flash_startErasing(refused[i]);
        CHECK(finishFlash() == FlashErrorcodes_WriteProtect && isOnlyChange(0, 0));
    }
    eraseFromMenu(FlashBank_Xenium256Bank2);
    CHECK(isErased(0x040000, 256 * KB) && isOnlyChange(0x040000, 256 * KB));

    // Also when the banks can't be checked: what was erased since is still known
    startXenium(1, true);
    fillBlocks("AbCd");
    UserBanks_scan();
    eraseFromMenu(FlashBank_Xenium512Bank2);
    Flash_cancel();
    UserBanks_scan();
    CHECK(isKnown("37"));
    Flash_finish();
    startXenium(3, false);

    // Two steps, without writing
    uint32_t steps = 0;
    fillBlocks("ABCD");
    switchOSBank(FlashBank_Xenium256Bank2);
    Flash_startErasing(FlashBank_Xenium256Bank2);
    for (int i = 0; i < 50000000 && Flash_getProgress().currentFlashOp != FlashOp_Completed; i++) {
        Flash_doNextStep();
        steps |= 1u << Flash_getProgress().currentFlashOp;
    }
    CHECK(steps == (1u << FlashOp_EraseInProgress | 1u << FlashOp_VerifyInProgress | 1u << FlashOp_Completed));
    Flash_finish();
    CHECK(isErased(0x040000, 256 * KB));

    // Flashing after an erase
    makeOSImage();
    CHECK(flashBank(FlashBank_Xenium256Bank2, 256 * KB) == FlashErrorcodes_NoError);
    CHECK(memcmp(&flashMemory[0x040000], image, 256 * KB) == 0 && UserBanks_hasBIOS(FlashBank_Xenium256Bank2));
}

static void testPrometheOS(void) {
    static const struct {
        uint8_t  minor;
        uint32_t size;
    } versions[] = {
        {3,  322},
        {4, 1273},
        {5, 1275},
        {6, 1553},
        {7, 3000}
    };

    startTest("Xenium: banks listed by PrometheOS");
    for (int i = 0; i < sizeof(versions) / sizeof(versions[0]); i++) {
        startXenium(1, false);
        fillBlocks("AbCd");
        savePrometheOS(versions[i].minor, versions[i].size, "2011");
        CHECK(isReported("567"));
        CHECK(isNamed(FlashBank_Xenium512Bank1, "BIOS number 0 with a")); // Cut
        CHECK(isNamed(FlashBank_Xenium256Bank4, "BIOS number 3 with a"));
        CHECK(UserBanks_getName(FlashBank_Xenium256Bank1) == NULL);

        flashMemory[0x1F8000 + versions[i].size - 1] ^= 1;
        CHECK(isReported("3578") && UserBanks_getName(FlashBank_Xenium512Bank1) == NULL);
    }

    startXenium(1, false);
    fillBlocks("Abcd");
    savePrometheOS(6, 1553, "4000");
    CHECK(isReported("9") && isNamed(FlashBank_Xenium1MBBank, "BIOS number 0 with a"));

    // Only what it has, whatever is in the banks
    fillBlocks("AbC.");
    savePrometheOS(6, 1553, "2000");
    CHECK(isReported("7") && UserBanks_getName(FlashBank_Xenium256Bank3) == NULL);
    fillBlocks("ABCD");
    savePrometheOS(6, 1553, "0000");
    CHECK(isReported(""));
    // Copy left behind by PrometheOS when it moves a bank
    fillBlocks("A.BA");
    savePrometheOS(6, 1553, "0011");
    CHECK(isReported("56"));
    fillBlocks("AA..");
    savePrometheOS(6, 1553, "0100");
    CHECK(isReported("4"));

    // Erased since by something else
    savePrometheOS(6, 1553, "1111");
    fillBlocks("A.B.");
    CHECK(isReported("35"));
    savePrometheOS(6, 1553, "2020");
    CHECK(isReported(""));
    fillBlocks("....");
    CHECK(isReported(""));

    // A newer version: what we flash can't be added to its list, so the banks are checked too
    savePrometheOS(7, 1553, "2000");
    fillBlocks("AbC.");
    CHECK(isReported("57") && isNamed(FlashBank_Xenium512Bank1, "BIOS number 0 with a"));
    fillBlocks("AB..");
    CHECK(isReported("34") && UserBanks_getName(FlashBank_Xenium512Bank1) == NULL);

    // Sizes that don't exist
    fillBlocks("ABCD");
    savePrometheOS(6, 1553, "3209");
    CHECK(isReported("") && UserBanks_getName(FlashBank_Xenium256Bank1) == NULL);
    // Its version isn't supported
    savePrometheOS(1, 322, "1111");
    CHECK(isReported("3456") && UserBanks_getName(FlashBank_Xenium256Bank1) == NULL);
}

// How many reads the check at startup needs. Each one takes about a microsecond.
static uint32_t countReads(void) {
    flashReadCount = 0;
    UserBanks_scan();
    return flashReadCount;
}

static void testScanTime(void) {
    // The first ones are what the full check needs a lot of time for
    static const char* const contents[] = {"....", "AAAA", "AA..", "ABCD", "Abcd"};

    startTest("Xenium: no long check with the list of PrometheOS");
    for (int i = 0; i < sizeof(contents) / sizeof(contents[0]); i++) {
        startXenium(1, false);
        fillBlocks(contents[i]);
        savePrometheOS(6, 1553, "1111");
        CHECK(countReads() < 16 * KB);
        memset(&flashMemory[0x1F8000], 0xFF, 8 * KB);
        CHECK(i >= 3 || countReads() > 32 * KB);
    }
}

#define LIST_START 0x1F8000
#define LIST_SIZE  (8 * KB)

typedef struct {
    uint8_t  minor;
    uint32_t size, entryCount, entrySize, nameOffset, autoBootOffset;
} ListFormat;

static const ListFormat listFormats[] = {
    {3,  322,  4, 44, 2, 43},
    {4, 1273, 16, 68, 4,  2},
    {5, 1275, 16, 68, 4,  2},
    {6, 1553, 16, 68, 4,  2},
};

static uint8_t* getEntry(const ListFormat* format, int block) {
    return &flashMemory[LIST_START + 8 + block * format->entrySize];
}

// What PrometheOS checks before using its settings, and that the ones that aren't about the 4 blocks are the same as before
static bool isListValid(const ListFormat* format, const char* slots) {
    const uint8_t* data  = &flashMemory[LIST_START];
    const uint32_t end   = 8 + 4 * format->entrySize;
    uint32_t       state = 0xFFFFFFFF, checksum;

    for (uint32_t i = 4; i < format->size; i++) {
        state = crc32update(state, data[i]);
    }
    memcpy(&checksum, data, 4);
    for (int i = 0; i < 4; i++) {
        if (getEntry(format, i)[1] != slots[i] - '0') {
            print("  Block %u has %u slots instead of %c\n", i, getEntry(format, i)[1], slots[i]);
            return false;
        }
    }
    return checksum == ~state && memcmp(&data[4], &before[LIST_START + 4], 4) == 0 &&
           memcmp(&data[end], &before[LIST_START + end], LIST_SIZE - end) == 0;
}

static bool isEntryEmpty(const ListFormat* format, int block) {
    for (uint32_t i = 0; i < format->entrySize; i++) {
        if (getEntry(format, block)[i] != 0) {
            return false;
        }
    }
    return true;
}

// Nothing else changed than this bank and the list
static bool isBankAndListChange(uint32_t start, uint32_t size) {
    for (uint32_t i = 0; i < XENIUM_FLASH_SIZE; i++) {
        if (flashMemory[i] != before[i] && (i < start || i >= start + size) && (i < LIST_START || i >= LIST_START + LIST_SIZE)) {
            return false;
        }
    }
    return true;
}

// Same result as flashing or erasing it for real, which takes a lot longer
static void setBankContent(int bank, bool hasBIOS) {
    memcpy(before, flashMemory, sizeof(before));
    for (uint32_t done = 0; done < banks[bank].size; done += 256 * KB) {
        if (hasBIOS) {
            memcpy(&flashMemory[banks[bank].start + done], image, 256 * KB);
        } else {
            memset(&flashMemory[banks[bank].start + done], 0xFF, 256 * KB);
        }
    }
    UserBanks_setContent(banks[bank].bank, hasBIOS);
}

static void testPrometheOSSave(void) {
    // With "1111" and "2020" before. The banks are in the same order as in the array.
    static const char* const flashed[][2] = {
        {"1111", "1020"},
        {"1111", "0120"},
        {"1111", "2010"},
        {"1111", "2001"},
        {"2011", "2020"},
        {"1120", "2020"},
        {"4000", "4000"}
    };
    static const char* const erased[][2] = {
        {"0111", "0020"},
        {"1011", "0020"},
        {"1101", "2000"},
        {"1110", "2000"},
        {"0011", "0020"},
        {"1100", "2000"},
        {"0000", "0000"}
    };
    char longName[60];

    startTest("Xenium: what is flashed and erased is saved in the list of PrometheOS");
    makeOSImage();
    for (int i = 0; i < sizeof(listFormats) / sizeof(listFormats[0]); i++) {
        const ListFormat* format = &listFormats[i];

        for (int options = 0; options < BANK_COUNT * 4; options++) {
            const int  bank    = options / 4;
            const int  isBig   = options & 1;
            const bool isXBE   = options & 2;
            const int  block   = banks[bank].start / (256 * KB);
            const bool isReal  = format->minor == 6 && isXBE == false && isBig == bank % 2; // Once for each bank
            FlashBank  toErase = banks[bank].bank;

            startXenium(1, isXBE);
            flash.isRecoverySticky = true;
            fillBlocks(isBig ? "AbCd" : "ABCD");
            savePrometheOS(format->minor, format->size, isBig ? "2020" : "1111");
            UserBanks_scan();
            UserBanks_setNextNameFromFile("Evox M8+ v1.6.bin");
            flashEraseCount = 0;
            if (isReal) {
                CHECK(flashBank(banks[bank].bank, 256 * KB) == FlashErrorcodes_NoError);
            } else {
                setBankContent(bank, true);
            }
            CHECK(flashEraseCount == (isReal ? banks[bank].size / (64 * KB) : 0) + 1 && xeniumBank == 1 && UserBanks_isSaveFailed() == false);
            CHECK(memcmp(&flashMemory[banks[bank].start], image, 256 * KB) == 0 && isBankAndListChange(banks[bank].start, banks[bank].size));
            CHECK(isListValid(format, flashed[bank][isBig]));
            CHECK(strcmp((char*)&getEntry(format, block)[format->nameOffset], "Evox M8+ v1.6") == 0);
            for (int restart = 0; restart < 2; restart++) {
                CHECK(UserBanks_hasBIOS(banks[bank].bank) && isNamed(banks[bank].bank, "Evox M8+ v1.6"));
                UserBanks_scan();
            }

            fillBlocks(isBig ? "AbCd" : "ABCD");
            savePrometheOS(format->minor, format->size, isBig ? "2020" : "1111");
            UserBanks_scan();
            if (isReal) {
                memcpy(before, flashMemory, sizeof(before));
                eraseBank(&toErase);
            } else {
                setBankContent(bank, false);
            }
            CHECK(isErased(banks[bank].start, banks[bank].size) && isBankAndListChange(banks[bank].start, banks[bank].size));
            CHECK(isListValid(format, erased[bank][isBig]));
            CHECK(isEntryEmpty(format, isBig ? block & ~1 : block));
            for (int restart = 0; restart < 2; restart++) {
                CHECK(UserBanks_hasBIOS(banks[bank].bank) == false && UserBanks_getName(banks[bank].bank) == NULL);
                UserBanks_scan();
            }
        }

        // The color and the automatic start stay, but not for a BIOS of another size
        startXenium(1, false);
        fillBlocks("ABCD");
        savePrometheOS(format->minor, format->size, "1111");
        getEntry(format, 2)[0]                      = 5;
        getEntry(format, 2)[format->autoBootOffset] = 1;
        uint32_t state                              = 0xFFFFFFFF;
        for (uint32_t j = 4; j < format->size; j++) {
            state = crc32update(state, flashMemory[LIST_START + j]);
        }
        state = ~state;
        memcpy(&flashMemory[LIST_START], &state, 4);
        UserBanks_scan();
        setBankContent(2, true);
        CHECK(isListValid(format, "1111"));
        CHECK(getEntry(format, 2)[0] == 5 && getEntry(format, 2)[format->autoBootOffset] == 1);
        CHECK(strcmp((char*)&getEntry(format, 2)[format->nameOffset], "BIOS") == 0);

        // Nothing to change
        flashEraseCount = 0;
        setBankContent(2, true);
        CHECK(flashEraseCount == 0 && isOnlyChange(0, 0) && UserBanks_isSaveFailed() == false);

        setBankContent(5, true);
        CHECK(isListValid(format, "1120"));
        CHECK(getEntry(format, 2)[0] == 2 && getEntry(format, 2)[format->autoBootOffset] == 0);

        // Names
        memset(longName, 'x', sizeof(longName));
        longName[sizeof(longName) - 1] = '\0';
        UserBanks_setNextName(longName);
        setBankContent(0, true);
        CHECK(isListValid(format, "1120"));
        CHECK(strlen((char*)&getEntry(format, 0)[format->nameOffset]) == 39 && isNamed(FlashBank_Xenium256Bank1, "xxxxxxxxxxxxxxxxxxxx"));
        UserBanks_setNextName(".a\"b\\c\x01");
        setBankContent(0, true);
        CHECK(isListValid(format, "1120"));
        CHECK(strcmp((char*)&getEntry(format, 0)[format->nameOffset], ".a_b_c_") == 0);
    }

    // No list, or one that can't be trusted: nothing is written there
    for (int i = 0; i < 4; i++) {
        startXenium(1, false);
        fillBlocks("ABCD");
        if (i != 0) {
            savePrometheOS(i == 1 ? 7 : i == 2 ? 1
                                               : 6,
                           1553, "1111");
        }
        if (i == 3) {
            flashMemory[LIST_START + 700] ^= 1;
        }
        UserBanks_scan();
        CHECK(flashBank(FlashBank_Xenium256Bank3, 256 * KB) == FlashErrorcodes_NoError);
        CHECK(isOnlyChange(0x080000, 256 * KB) && UserBanks_isSaveFailed() == (i == 3));                    // The others don't have to be updated
        CHECK(isNamed(FlashBank_Xenium256Bank3, PROG_NAME) && UserBanks_hasBIOS(FlashBank_Xenium256Bank3)); // Its own one, not from the list
    }
    CHECK(strncmp(getBankListProblem(), "Can't read it: ", 15) == 0);

    // Damaged since the start
    startXenium(1, false);
    fillBlocks("ABCD");
    savePrometheOS(6, 1553, "1111");
    UserBanks_scan();
    flashMemory[LIST_START + 700] ^= 1;
    CHECK(flashBank(FlashBank_Xenium256Bank3, 256 * KB) == FlashErrorcodes_NoError);
    CHECK(isOnlyChange(0x080000, 256 * KB) && UserBanks_isSaveFailed());
    CHECK(strncmp(PrometheOS_getSaveProblem(), "Can't read it: ", 15) == 0 && contains(PrometheOS_getSaveProblem(), "version 1.6.0."));

    // Failed flash: the list isn't updated
    startXenium(1, false);
    fillBlocks("ABCD");
    savePrometheOS(6, 1553, "1111");
    UserBanks_scan();
    flash.brokenByte = 0x080000 + 100;
    CHECK(flashBank(FlashBank_Xenium512Bank2, 256 * KB) == FlashErrorcodes_FailedVerify && isOnlyChange(0x080000, 512 * KB));

    // The chip looks ready before the end of the erase
    startXenium(1, false);
    fillBlocks("ABCD");
    savePrometheOS(6, 1553, "1111");
    UserBanks_scan();
    flash.isStatusUnsteady = true;
    CHECK(flashBank(FlashBank_Xenium256Bank3, 256 * KB) == FlashErrorcodes_NoError && UserBanks_isSaveFailed() == false);
    CHECK(isBankAndListChange(0x080000, 256 * KB) && isListValid(&listFormats[3], "1111"));

    // The BIOS is fine, but not the list. Then from a file, with its name.
    startXenium(1, false);
    fillBlocks("ABCD");
    savePrometheOS(6, 1553, "1111");
    UserBanks_scan();
    memcpy(before, flashMemory, sizeof(before));
    flash.brokenByte = LIST_START + 8 + 5;
    clearScreen();
    currentFlashBank = FlashBank_Xenium256Bank1;
    __real_FlashFileFromBuffer(image, 256 * KB, true);
    CHECK(contains(screen, "Flashing successful") && contains(screen, "Unable to update the list of PrometheOS."));
    CHECK(contains(screen, "Can't write byte 13: FF instead of "));
    CHECK(isBankAndListChange(0, 256 * KB) && xeniumBank == 1);

    // The erase doesn't work
    startXenium(1, false);
    fillBlocks("ABCD");
    savePrometheOS(6, 1553, "1111");
    UserBanks_scan();
    flash.stuckByte = LIST_START + 100;
    setBankContent(0, true);
    CHECK(UserBanks_isSaveFailed() && strcmp(PrometheOS_getSaveProblem(), "Can't erase it.") == 0 && xeniumBank == 1);

    startXenium(1, false);
    fillBlocks("ABCD");
    memcpy(flashMemory, image, 256 * KB);
    savePrometheOS(6, 1553, "1111");
    UserBanks_scan();
    formatDisk();
    FlashBank source = FlashBank_Xenium256Bank1;
    SELECT("E:|Save in \\XBlast\\bios", dumpBank(&source));
    currentFlashBank  = FlashBank_Xenium512Bank2;
    isFlashingAllowed = true;
    clearScreen();
    memcpy(before, flashMemory, sizeof(before));
    SELECT("E:|[XBlast]|[bios]|256_1_1.bin", flashFromHDD(NULL));
    CHECK(contains(screen, "Flashing successful") && contains(screen, "Unable") == false);
    CHECK(isNamed(FlashBank_Xenium512Bank2, "256_1_1") && isListValid(&listFormats[3], "1120"));
    __real_FlashFileFromBuffer(image, 256 * KB, true); // Without a file
    CHECK(isNamed(FlashBank_Xenium512Bank2, "BIOS"));
}

// The banks that were flashed weren't saved, without a message, and were missing from the menu after a restart
static void testPrometheOSRetry(void) {
    const ListFormat* format = &listFormats[3];

    startTest("Xenium: the list of PrometheOS can't be read at first");
    makeOSImage();
    for (int tries = 1; tries <= 2; tries++) { // Still at startup
        startXenium(1, true);
        fillBlocks("ABCD");
        savePrometheOS(6, 1553, "1010");
        flash.lostReads = (tries - 1) * LIST_SIZE + 1;
        CHECK(isReported("35") && flash.lostReads == 0);
    }

    for (int hasBIOS = 0; hasBIOS < 2; hasBIOS++) { // Only when a bank is flashed or erased
        startXenium(1, true);
        fillBlocks("ABCD");
        savePrometheOS(6, 1553, "1010");
        flash.lostReads = 3 * LIST_SIZE;
        CHECK(isReported("3456") && UserBanks_getName(FlashBank_Xenium256Bank1) == NULL);
        UserBanks_setNextName("XBlast OS");
        setBankContent(hasBIOS ? 1 : 2, hasBIOS);
        CHECK(UserBanks_isSaveFailed() == false && isListValid(format, hasBIOS ? "1110" : "1000") && xeniumBank == 1);
        for (int restart = 0; restart < 2; restart++) {
            CHECK(isKnown(hasBIOS ? "345" : "3") && isNamed(FlashBank_Xenium256Bank1, "BIOS number 0 with a"));
            CHECK(hasBIOS == false || isNamed(FlashBank_Xenium256Bank2, "XBlast OS"));
            UserBanks_scan();
        }
    }

    // It looked damaged at startup
    startXenium(1, true);
    fillBlocks("ABCD");
    savePrometheOS(6, 1553, "1010");
    flashMemory[LIST_START + 700] ^= 1;
    CHECK(isReported("3456"));
    flashMemory[LIST_START + 700] ^= 1;
    setBankContent(1, true);
    CHECK(UserBanks_isSaveFailed() == false && isListValid(format, "1110") && isKnown("345"));

    // From a newer version: the names are used, but not for what is no longer there
    startXenium(1, true);
    fillBlocks("AB.D");
    savePrometheOS(7, 1553, "1010");
    flash.lostReads = 3 * LIST_SIZE;
    CHECK(isReported("346"));
    setBankContent(1, true);
    CHECK(UserBanks_isSaveFailed() == false && isOnlyChange(0x040000, 256 * KB) && isKnown("346"));
    CHECK(isNamed(FlashBank_Xenium256Bank1, "BIOS number 0 with a"));
}

// XBlast OS, repeated until the bank is full. The last byte makes it another version.
static void putOS(int bank, uint8_t version) {
    for (uint32_t done = 0; done < banks[bank].size; done += 256 * KB) {
        memcpy(&flashMemory[banks[bank].start + done], image, 256 * KB);
        flashMemory[banks[bank].start + done + 256 * KB - 1] ^= version;
    }
}

// Register values of the banks in the main menu
static bool isMenu(const char* expected) {
    char text[20] = "";

    for (int i = 0; i < BANK_COUNT; i++) {
        if (UserBanks_isInMenu(banks[i].bank)) {
            sprintf(&text[strlen(text)], "%u", banks[i].value);
        }
    }
    if (strcmp(text, expected) != 0) {
        print("  The menu has \"%s\" instead of \"%s\"\n", text, expected);
        return false;
    }
    return true;
}

static void testOSInMenu(void) {
    static const char* const lists[]  = {NULL, "0000", "1111"}; // Of PrometheOS
    char                     value[2] = "";

    startTest("Xenium: XBlast OS is always in the main menu");
    makeOSImage();
    for (int bank = 0; bank < BANK_COUNT; bank++) {
        value[0] = '0' + banks[bank].value;
        for (int options = 0; options < 6; options++) {
            const char* list  = lists[options / 2];
            const bool  isXBE = options & 1;

            if (isXBE && list == lists[2]) {
                continue; // It has other banks at the same place
            }
            startXenium(isXBE ? 1 : banks[bank].value, isXBE);
            fillBlocks("....");
            putOS(bank, 0);
            if (list != NULL) {
                savePrometheOS(6, 1553, list);
            }
            UserBanks_scan();
            if (list != lists[2]) {
                CHECK(isMenu(value) && strcmp(UserBanks_getName(banks[bank].bank), PROG_NAME) == 0);
            }
            CHECK(UserBanks_isInMenu(banks[bank].bank));
            CHECK(isXBE || UserBanks_hasBIOS(banks[bank].bank) == false); // Still can't be erased
        }
    }

    // Next to other ones
    startXenium(1, true);
    fillBlocks("A.C.");
    putOS(1, 0);
    savePrometheOS(6, 1553, "1010");
    UserBanks_scan();
    CHECK(isMenu("345") && isNamed(FlashBank_Xenium256Bank1, "BIOS number 0 with a") && isNamed(FlashBank_Xenium256Bank2, PROG_NAME));

    // In the list, with its name
    savePrometheOS(6, 1553, "1110");
    UserBanks_scan();
    CHECK(isMenu("345") && isNamed(FlashBank_Xenium256Bank2, "BIOS number 1 with a"));

    // Twice the same one, or two versions
    for (int version = 0; version < 2; version++) {
        startXenium(1, true);
        fillBlocks("....");
        putOS(0, 0);
        putOS(1, version);
        savePrometheOS(6, 1553, "1100");
        UserBanks_scan();
        CHECK(isMenu("34"));
        savePrometheOS(6, 1553, "1000");
        UserBanks_scan();
        CHECK(isMenu("34"));
        savePrometheOS(6, 1553, "2000");
        UserBanks_scan();
        CHECK(isMenu(version == 0 ? "7" : "347"));
        savePrometheOS(6, 1553, "0000");
        UserBanks_scan();
        CHECK(isMenu(version == 0 ? "7" : "34"));
    }

    // Half of it is flashed again, then the rest is erased
    startXenium(1, true);
    fillBlocks("....");
    putOS(4, 0);
    savePrometheOS(6, 1553, "2000");
    UserBanks_scan();
    CHECK(isMenu("7"));
    fillBlocks("A...");
    putOS(1, 0);
    UserBanks_setNextName("Other");
    UserBanks_setContent(FlashBank_Xenium256Bank1, true);
    for (int restart = 0; restart < 2; restart++) {
        CHECK(isMenu("34") && isNamed(FlashBank_Xenium256Bank1, "Other") && xeniumBank == 1);
        UserBanks_scan();
    }
    setBankContent(1, false);
    for (int restart = 0; restart < 2; restart++) {
        CHECK(isMenu("3"));
        UserBanks_scan();
    }
}

// Seen on a console: the empty banks showed up, as the check was still reading the recovery bank
static void testStickyRecovery(void) {
    startTest("Xenium: a modchip that stays in the recovery bank");
    for (int isXBE = 0; isXBE < 2; isXBE++) {
        startXenium(1, isXBE);
        flash.isRecoverySticky = true;
        memset(&flashMemory[0x1C0000], 0xFF, 256 * KB);
        fillBlocks("A...");
        savePrometheOS(6, 1553, "1000");
        CHECK(isReported("3") && isNamed(FlashBank_Xenium256Bank1, "BIOS number 0 with a"));
        CHECK(UserBanks_isInMenu(FlashBank_Xenium512Bank2) == false);
        savePrometheOS(6, 1553, "1020"); // Still listed after erasing it
        CHECK(isReported("3"));
        savePrometheOS(6, 1553, "1010");
        fillBlocks("A.B.");
        CHECK(isReported("35"));
    }
}

static void testXeniumOS(void) {
    static const char items[] = "VirtualBank0.Name=Main\nVirtualBank0.Type=2\nVirtualBank0.Path=\nVirtualBank0.Bank=7\nVirtualBank0.LedColor=2\n"
                                "VirtualBank1.Name=On the hard drive\nVirtualBank1.Type=1\nVirtualBank1.Path=E:\\bios.bin\nVirtualBank1.Bank=5\n"
                                "VirtualBank2.Name=\nVirtualBank2.Type=0\nVirtualBank2.Path=\nVirtualBank2.Bank=0\n"
                                "VirtualBank7.Name=\nVirtualBank7.Type=2\nVirtualBank7.Path=\nVirtualBank7.Bank=131\n"
                                "VirtualBank11.Name=Last one\x01 with a very long name that does not fit on a line\nVirtualBank11.Type=2\nVirtualBank11.Bank=6\n"
                                "VirtualBank99.Name=Too many\nVirtualBank99.Type=2\nVirtualBank99.Bank=5\nVirtualBank\nVirtualBank3\n";

    startTest("Xenium: banks listed by XeniumOS");
    startXenium(1, false);
    fillBlocks("AbCd");
    saveXeniumOS(items);
    CHECK(isReported("567"));
    CHECK(isNamed(FlashBank_Xenium512Bank1, "Main") && isNamed(FlashBank_Xenium256Bank4, "Last one? with a ver"));
    CHECK(UserBanks_getName(FlashBank_Xenium256Bank3) == NULL);

    // The one that is installed. The settings of the other can be older.
    savePrometheOS(6, 1553, "1000");
    CHECK(isReported("3") && UserBanks_getName(FlashBank_Xenium512Bank1) == NULL);
    memset(&flashMemory[0x1F8000], 0x63, 16 * KB);

    saveXeniumOS(items);
    flashMemory[0x1FC000 + 60] ^= 1;
    CHECK(isReported("3578") && UserBanks_getName(FlashBank_Xenium512Bank1) == NULL);
    memset(&flashMemory[0x1FC000], 0xFF, 16 * KB);
    CHECK(isReported("3578"));
    memset(&flashMemory[0x1FC000], 0x00, 16 * KB);
    CHECK(isReported("3578"));
}

static bool loadCFG(void) {
    XBlastSettings loaded;

    if (readSettingsFile(&loaded) != 0) {
        return false;
    }
    importNewSettingsFromCFGLoad(&loaded);
    return true;
}

static void testSettingsFile(void) {
    startTest("Xenium: xblast.cfg, also from another modchip");
    startXenium(1, false);
    formatDisk();
    for (int i = 0; i < BANK_COUNT; i++) {
        xblastSettings.OSsettings.activeBank = banks[i].bank;
        xblastSettings.OSsettings.altBank    = BNKFULLTSOP;
        CHECK(saveSettingsFile() == 0);
        xblastSettings.OSsettings.activeBank = BNKOS;
        xblastSettings.OSsettings.altBank    = BNKOS;
        CHECK(loadCFG());
        CHECK(xblastSettings.OSsettings.activeBank == banks[i].bank && xblastSettings.OSsettings.altBank == BNKFULLTSOP);
    }

    setModchip(MODCHIP_ID_V1, false);
    CHECK(loadCFG());
    CHECK(xblastSettings.OSsettings.activeBank == BNKOS);
    xblastSettings.OSsettings.activeBank = BNK256;
    CHECK(saveSettingsFile() == 0);
    setModchip(MODCHIP_ID_XENIUM, false);
    CHECK(loadCFG());
    CHECK(xblastSettings.OSsettings.activeBank == BNKOS);
}

#define LAST_BANK_START 0x100000

static void testLastBank(void) {
    FlashBank      bank = FlashBank_Xenium512Bank3;
    FATXPartition* partition;
    FATXFILEINFO   file;

    startTest("Xenium: the third 512KB bank, only without XeniumOS");
    for (int value = 1; value <= 10; value++) {
        for (int isXBE = 0; isXBE < 2; isXBE++) {
            const bool isThere = isXBE == 0 && value <= 2;

            startXenium(value, isXBE);
            CHECK(getUserBankCount() == (isThere ? 8 : 7) && isUserBank(bank) == isThere && isBankOfThisModchip(bank) == (isThere && value == 1));
            switchOSBank(bank);
            CHECK(xeniumBank == (isThere ? 2 : value));
            switchOSBank(FlashBank_OSBank);
            Xenium_selectBootBank(bank); // As a script does
            CHECK(xeniumBank == (isThere ? 2 : value));
        }
    }
    startXenium(1, false);
    CHECK(getModchipBankSize(bank) == 512 * KB && canEraseBank(bank) && isUsedByOS(bank) == false);
    xblastSettings.OSsettings.activeBank = bank;
    validateSettings(&xblastSettings);
    CHECK(xblastSettings.OSsettings.activeBank == bank);
    startXenium(4, false);
    xblastSettings.OSsettings.activeBank = bank;
    validateSettings(&xblastSettings);
    CHECK(xblastSettings.OSsettings.activeBank == BNKOS);

    startTest("Xenium: flashing and erasing the third 512KB bank");
    makeOSImage();
    for (int i = 0; i < 256 * KB; i++) {
        image[256 * KB + i] = i * 5;
    }
    memcpy(image, "\x03\x00\x00\xFF\x08\x00\x00\xFF", 8);
    for (int hasList = 0; hasList < 2; hasList++) {
        static uint8_t list[8 * KB];

        startXenium(1, false);
        fillBlocks("A.B.");
        if (hasList) {
            savePrometheOS(6, 1553, "1010");
        }
        memcpy(list, &flashMemory[0x1F8000], sizeof(list));
        UserBanks_scan(); // There is something in it, as XeniumOS leaves it
        CHECK(isKnown("35") && UserBanks_isInMenu(bank) == false);

        CHECK(flashBank(bank, 1024 * KB) == FlashErrorcodes_FileSizeError && isOnlyChange(0, 0));
        CHECK(flashBank(bank, 512 * KB) == FlashErrorcodes_NoError);
        CHECK(memcmp(&flashMemory[LAST_BANK_START], image, 512 * KB) == 0 && isOnlyChange(LAST_BANK_START, 512 * KB) && xeniumBank == 1);
        updateBankList(bank, true);
        CHECK(UserBanks_isInMenu(bank) && isKnown("35") && getBankListProblem() == NULL);
        CHECK(UserBanks_getName(bank) == NULL); // It can't be saved
        UserBanks_scan();                       // After a restart
        CHECK(UserBanks_isInMenu(bank) && isKnown("35") && xeniumBank == 1);

        memcpy(before, flashMemory, sizeof(before));
        switchOSBank(bank);
        Flash_startErasing(bank);
        CHECK(finishFlash() == FlashErrorcodes_NoError && isOnlyChange(LAST_BANK_START, 512 * KB));
        updateBankList(bank, false);
        CHECK(UserBanks_isInMenu(bank) == false && isKnown("35"));
        UserBanks_scan();
        CHECK(UserBanks_isInMenu(bank) == false && isKnown("35"));
        CHECK(memcmp(list, &flashMemory[0x1F8000], sizeof(list)) == 0);
    }

    // PrometheOS could use the entry after its own 4 for something else
    startXenium(1, false);
    savePrometheOS(6, 1553, "1010");
    flashMemory[0x1F8000 + 8 + 4 * 68 + 1] = 2;
    UserBanks_scan();
    CHECK(UserBanks_isInMenu(bank) == false);

    startTest("Xenium: XBlast OS in the third 512KB bank");
    makeOSImage();
    startXenium(1, false);
    CHECK(flashBank(bank, 256 * KB) == FlashErrorcodes_NoError); // Twice
    UserBanks_scan();
    CHECK(UserBanks_isInMenu(bank) && isNamed(bank, PROG_NAME));
    startXenium(2, false);
    CHECK(getStartUserBank() == findUserBank(bank) && isUsedByOS(bank) && canEraseBank(bank) == false && areSettingsInFlash() == false);
    CHECK(flashBank(bank, 256 * KB) == FlashErrorcodes_WriteProtect && isOnlyChange(0, 0));

    startXenium(1, false);
    formatDisk();
    SELECT("E:|Save in \\XBlast\\bios", dumpBank(&bank));
    partition = FATXOpenDrive(0, 'E');
    CHECK(LoadFATXFile(partition, "\\XBlast\\bios\\512_3_1.bin", &file));
    CHECK(file.fileSize == 512 * KB && memcmp(file.buffer, &flashMemory[LAST_BANK_START], 512 * KB) == 0);
    free(file.buffer);
    CloseFATXPartition(partition);
}

static void testLPCPages(void) {
    startTest("Developer tools: read and write LPC registers");
    resetXbox(NO_MODCHIP, false);
    resetXeniumFlash(3);
    xeniumLED = 0;

    // 17 times left is 0xEE, the LED
    clearScreen();
    buttons = "llllllllllllllllldrrrrrdA";
    LPCIOWrite(NULL);
    CHECK(contains(screen, "Address: 0x00EE") && contains(screen, "Data: 0x05") && xeniumLED == 5);
    clearScreen();
    buttons = "YXllllllllllllllllldAuArlldS"; // A on the address adds 0x10
    LPCIORead(NULL);
    CHECK(contains(screen, "Address: 0x10FF") && contains(screen, "Data: 0x55"));
    CHECK(contains(screen, "Address: 0x00FD") && contains(screen, "Data: 0xFF"));
    buttons = NULL;
}

static FlashErrorcodes flashOS(FlashBank bank) {
    memcpy(before, flashMemory, sizeof(before));
    switchOSBank(bank);
    Flash_startWritingOS(image, 256 * KB, bank, false);
    return finishFlash();
}

static bool hasSettings(uint32_t start) {
    return isErased(start + 192 * KB, 32 * KB) == false;
}

static void testSystemBanks(void) {
    static const struct {
        uint8_t bootBank;
        bool    isXBE;
    } starts[] = {
        { 1, false},
        { 4, false},
        {10, false},
        { 5,  true},
        {10,  true}
    };

    startTest("Xenium: XBlast OS in the main and recovery banks");
    for (int i = 0; i < sizeof(starts) / sizeof(starts[0]); i++) {
        for (int isRecovery = 0; isRecovery <= 1; isRecovery++) {
            const uint32_t start = isRecovery ? 0x1C0000 : 0x180000;
            FlashBank      bank  = isRecovery ? FlashBank_XeniumRecovery : FlashBank_XeniumMain;

            if (starts[i].isXBE == false && starts[i].bootBank == (isRecovery ? 10 : 1)) {
                bank = FlashBank_OSBank; // An update
            }
            makeOSImage();
            startXenium(starts[i].bootBank, starts[i].isXBE);
            flash.isRecoverySticky = true;
            fillBlocks("ABCD");
            savePrometheOS(6, 1553, "1111");
            saveXeniumOS("");
            flashMemory[0x1FA123] = 0x12; // Unknown, but not ours
            UserBanks_scan();
            xblastSettings.OSsettings.fanSpeed = 44;
            CHECK(flashOS(bank) == FlashErrorcodes_NoError);
            CHECK(xeniumBank == starts[i].bootBank && isOnlyChange(start, 256 * KB));
            CHECK(memcmp(&flashMemory[start], image, 150 * KB) == 0);
            CHECK(memcmp(&flashMemory[start + 255 * KB], &image[255 * KB], KB) == 0);
            CHECK(hasSettings(start) == (isRecovery == false));
            if (isRecovery) {
                CHECK(memcmp(&flashMemory[0x1F8000], &before[0x1F8000], 31 * KB) == 0);
            }

            // The list of PrometheOS still works
            CHECK(flashBank(FlashBank_Xenium256Bank1, 256 * KB) == FlashErrorcodes_NoError && UserBanks_isSaveFailed() == false);
            CHECK(isBankAndListChange(0, 256 * KB) && isListValid(&listFormats[3], "1111"));

            // What it does once started from there
            static uint8_t chip[XENIUM_FLASH_SIZE];
            memcpy(chip, flashMemory, sizeof(chip));
            startXenium(isRecovery ? 10 : 1, false);
            memcpy(flashMemory, chip, sizeof(chip));
            memcpy(before, chip, sizeof(before));
            xblastSettings.OSsettings.fanSpeed = 20;
            CHECK(areSettingsInFlash() == (isRecovery == false));
            CHECK(bootReadXBlastOSSettings() && (xblastSettings.OSsettings.fanSpeed == 44) == (isRecovery == false));
            xblastSettings.OSsettings.fanSpeed = 61;
            CHECK(SaveXBlastOSSettings());
            CHECK(isOnlyChange(start + 192 * KB, isRecovery ? 0 : 64 * KB));
            if (isRecovery) {
                Flash_startSavingSettings();
                CHECK(finishFlash() == FlashErrorcodes_WriteProtect && isOnlyChange(0, 0));
            }
        }
    }

    // The main bank keeps the settings that it has
    makeOSImage();
    startXenium(1, false);
    xblastSettings.OSsettings.fanSpeed = 44;
    CHECK(flashOS(FlashBank_OSBank) == FlashErrorcodes_NoError);
    static uint8_t withSettings[256 * KB];
    memcpy(withSettings, &flashMemory[0x180000], sizeof(withSettings));
    startXenium(4, false);
    memcpy(&flashMemory[0x180000], withSettings, sizeof(withSettings));
    xblastSettings.OSsettings.fanSpeed = 90;
    CHECK(flashOS(FlashBank_XeniumMain) == FlashErrorcodes_NoError && memcmp(&flashMemory[0x180000], withSettings, sizeof(withSettings)) == 0);
    CHECK(xblastSettings.OSsettings.fanSpeed == 90);

    // An image that was dumped with settings: they don't go to the recovery bank
    memcpy(image, withSettings, sizeof(withSettings));
    CHECK(hasSettings(0x180000) && flashOS(FlashBank_XeniumRecovery) == FlashErrorcodes_NoError);
    CHECK(hasSettings(0x1C0000) == false && memcmp(&flashMemory[0x1C0000], image, 150 * KB) == 0);
    startXenium(10, false);
    CHECK(flashOS(FlashBank_OSBank) == FlashErrorcodes_NoError && hasSettings(0x1C0000) == false);

    // The ones of the main bank aren't used either
    startXenium(10, false);
    memcpy(&flashMemory[0x180000], withSettings, sizeof(withSettings));
    memcpy(&flashMemory[0x1C0000], withSettings, sizeof(withSettings)); // From an older version
    xblastSettings.OSsettings.fanSpeed = 90;
    CHECK(bootReadXBlastOSSettings() && xblastSettings.OSsettings.fanSpeed != 44 && xblastSettings.OSsettings.fanSpeed != 90);

    // Only XBlast OS, and only in the bank that is selected
    for (int i = 0; i <= 1; i++) {
        const FlashBank bank = i ? FlashBank_XeniumRecovery : FlashBank_XeniumMain;

        makeOSImage();
        startXenium(4, false);
        CHECK(flashBank(bank, 256 * KB) == FlashErrorcodes_WriteProtect && isOnlyChange(0, 0));
        Flash_startWritingOS(image, 256 * KB, bank, false);
        CHECK(finishFlash() == FlashErrorcodes_WriteProtect && isOnlyChange(0, 0));
        image[1000] ^= 1;
        CHECK(flashOS(bank) == FlashErrorcodes_MD5Mismatch && isOnlyChange(0, 0));
        memset(&image[255 * KB], 0, KB);
        CHECK(flashOS(bank) == FlashErrorcodes_InvalidUpdateFile && isOnlyChange(0, 0));

        // From the menu
        makeOSImage();
        currentFlashBank = bank;
        isDialogRefused  = true;
        clearScreen();
        __real_FlashFileFromBuffer(image, 256 * KB, false); // Always asks
        CHECK(contains(screen, i ? "to the recovery bank?" : "to the main bank?") && contains(screen, "Flashing aborted.") && isOnlyChange(0, 0));
        isDialogRefused = false;
        clearScreen();
        __real_FlashFileFromBuffer(image, 256 * KB, false);
        CHECK(contains(screen, "Flashing successful") && isOnlyChange(i ? 0x1C0000 : 0x180000, 256 * KB) && isOnlyChange(0, 0) == false && xeniumBank == 4);
    }

    formatDisk();
    FlashBank      bank = FlashBank_XeniumRecovery;
    FATXPartition* partition;
    FATXFILEINFO   file;
    SELECT("E:|Save in \\XBlast\\bios", dumpBank(&bank));
    partition = FATXOpenDrive(0, 'E');
    CHECK(LoadFATXFile(partition, "\\XBlast\\bios\\recovery_1.bin", &file));
    CHECK(file.fileSize == 256 * KB && memcmp(file.buffer, &flashMemory[0x1C0000], 256 * KB) == 0 && xeniumBank == 4);
    free(file.buffer);
    CloseFATXPartition(partition);
}

void testXenium(void) {
    testDetection();
    testBankRegister();
    testModchipChoice();
    testUserBank();
    testFlashBanks();
    testProtection();
    testOSBank();
    testRegisters();
    testXeniumMenus();
    testScreen();
    testBankContent();
    testFlashedBanks();
    testErase();
    testPrometheOS();
    testScanTime();
    testPrometheOSSave();
    testPrometheOSRetry();
    testOSInMenu();
    testStickyRecovery();
    testXeniumOS();
    testSettingsFile();
    testLastBank();
    testLPCPages();
    testSystemBanks();
}
