#include "BiosIdentifier.h"
#include "BootFATX.h"
#include "FlashDriver.h"
#include "FlashLowLevel.h"
#include "FlashMenuActions.h"
#include "FlashUi.h"
#include "LEDMenuActions.h"
#include "MenuActions.h"
#include "MenuInits.h"
#include "ModchipMenuActions.h"
#include "boot.h"
#include "config.h"
#include "fakeFlash.h"
#include "fakes.h"
#include "lib/LPCMod/BootLPCMod.h"
#include "lib/LPCMod/Xenium.h"
#include "md5.h"
#include "string.h"
#include "tests.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/scriptEngine/xblastScriptEngine.h"
#include "xblast/settings/xblastSettings.h"
#include "xblast/settings/xblastSettingsImportExport.h"

#define KB 1024

void                 __real_FlashFileFromBuffer(unsigned char *buffer, unsigned int size, bool askConfirm);

static unsigned char image[1024 * KB];
static unsigned char before[XENIUM_FLASH_SIZE];

// Register value of each user bank, and what it covers
static const struct {
    FlashBank     bank;
    unsigned char value;
    unsigned int  start, size;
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

// As pc_tools/imagebld does
static void makeOSImage(void) {
    struct BiosIdentifier *id = (struct BiosIdentifier *)&image[256 * KB - sizeof(struct BiosIdentifier)];
    MD5_CTX                md5;

    memset(image, 0xFF, sizeof(image));
    for (int i = 0; i < 150 * KB; i++) {
        image[i] = i * 13 + (i >> 9);
    }
    image[0]          = 0x09;
    image[3]          = 0xFF;
    id->HeaderVersion = CurrentHeaderVersion;
    id->Option1       = Option1_SaveSettingsLocationBit;
    id->BiosSize      = 150 * KB;
    strcpy(id->Name, PROG_NAME);
    MD5Init(&md5);
    MD5Update(&md5, image, id->BiosSize);
    MD5Final(id->MD5Hash, &md5);
}

// Goes through the real detection
static void startXenium(unsigned char bootBank, bool isXBE) {
    resetXbox(NO_MODCHIP, isXBE);
    resetXeniumFlash(bootBank);
    Flash_Init();
    identifyModchipHardware();
    CHECK(isXenium() && xeniumBank == bootBank);

    populateSettingsStructWithDefault(&LPCmodSettings);
    memcpy(&LPCmodSettingsOrigFromFlash, &LPCmodSettings, sizeof(LPCmodSettings));
}

static FlashErrorcodes finish(void) {
    FlashProgress progress = Flash_getProgress();

    for (int i = 0; i < 50000000 && progress.currentFlashOp != FlashOp_Completed && progress.currentFlashOp != FlashOp_Error; i++) {
        Flash_executeFlashFSM();
        progress = Flash_getProgress();
    }
    Flash_freeFlashFSM();
    return progress.currentFlashOp == FlashOp_Completed ? FlashErrorcodes_NoError : progress.flashErrorCode;
}

static FlashErrorcodes flashBank(FlashBank bank, unsigned int size) {
    memcpy(before, flashMemory, sizeof(before));
    switchOSBank(bank);
    Flash_XBlastUserBankFlash(image, size, 0, bank);
    return finish();
}

// Nothing changed out of this range
static bool isOnlyChange(unsigned int start, unsigned int size) {
    return memcmp(flashMemory, before, start) == 0 &&
           memcmp(&flashMemory[start + size], &before[start + size], XENIUM_FLASH_SIZE - start - size) == 0;
}

static void testDetection(void) {
    startTest("Xenium: detection");
    startXenium(1, false);
    CHECK(strcmp(getModchipName(), "Xenium") == 0);
    CHECK(flashDevice.flashType.m_dwLengthInBytes == XENIUM_FLASH_SIZE);
    CHECK(isXBlastCompatible() == false && isLCDSupported() == false && isXecuter3() == false);

    // Doesn't answer to the commands of other chips
    FlashLowLevel_SetByteMode(false);
    CHECK(FlashLowLevel_ReadDevice() == false);

    resetXbox(NO_MODCHIP, false);
    resetFlash();
    CHECK(Xenium_isDetected() == false);
}

static void testFlashBanks(void) {
    startTest("Xenium: flashing each bank, without changing anything else");
    makeOSImage();
    for (int i = 0; i < BANK_COUNT; i++) {
        startXenium(1, false);
        flashEraseCount = 0;
        CHECK(flashBank(banks[i].bank, 256 * KB) == FlashErrorcodes_NoError);
        for (unsigned int done = 0; done < banks[i].size; done += 256 * KB) {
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
    for (unsigned char bootBank = 1; bootBank <= 10; bootBank++) {
        startXenium(bootBank, false);
        for (int i = 0; i < sizeof(others) / sizeof(others[0]); i++) {
            CHECK(flashBank(others[i], 256 * KB) == FlashErrorcodes_WriteProtect);
            CHECK(isOnlyChange(0, 0) && xeniumBank == bootBank);
        }

        // The bank of a BIOS that started the XBE
        startXenium(bootBank, true);
        CHECK(flashBank(FlashBank_OSBank, 256 * KB) == FlashErrorcodes_WriteProtect);
        Flash_XBlastOSBankFlash(image, 256 * KB, 0, false);
        CHECK(finish() == FlashErrorcodes_WriteProtect);
        Flash_SaveXBlastOSSettings();
        CHECK(finish() == FlashErrorcodes_WriteProtect);
        LPCmodSettings.OSsettings.fanSpeed = 50;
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
    Flash_XBlastUserBankFlash(image, 256 * KB, 0, FlashBank_Xenium256Bank1);
    CHECK(finish() == FlashErrorcodes_WriteProtect);
    CHECK(isOnlyChange(0, 0));

    // The whole chip can't be erased, even if nothing else works
    startXenium(1, false);
    flash.sectorErase = false;
    CHECK(flashBank(FlashBank_Xenium1MBBank, 256 * KB) == FlashErrorcodes_FailedErase);
    FlashLowLevel_InititiateChipErase();
    CHECK(isOnlyChange(0, 0));
}

static void testOSBank(void) {
    static const unsigned char bootBanks[] = {1, 2, 3, 4, 5, 6, 7, 8, 9};
    static const unsigned int  starts[]    = {0x180000, 0x100000, 0, 0x040000, 0x080000, 0x0C0000, 0, 0x080000, 0};
    _LPCmodSettings            defaults;

    startTest("Xenium: updates, and settings that are never saved in the user banks");
    for (int i = 0; i < sizeof(bootBanks); i++) {
        const unsigned int size       = bootBanks[i] == 9 ? 1024 * KB : bootBanks[i] >= 7 ? 512 * KB
                                                                                          : 256 * KB;
        const bool         isUserBank = bootBanks[i] >= 3;

        makeOSImage();
        startXenium(bootBanks[i], false);
        CHECK(areSettingsInFlash() == (isUserBank == false));
        memcpy(&defaults, &LPCmodSettings, sizeof(defaults));
        LPCmodSettings.OSsettings.fanSpeed = 44;
        memcpy(before, flashMemory, sizeof(before));
        Flash_XBlastOSBankFlash(image, 256 * KB, 0, false);
        CHECK(finish() == FlashErrorcodes_NoError);
        // All the copies are updated, the console starts from the last one
        for (unsigned int done = 0; done < size; done += 256 * KB) {
            CHECK(memcmp(&flashMemory[starts[i] + done], image, isUserBank ? 256 * KB : 150 * KB) == 0);
        }
        CHECK(isOnlyChange(starts[i], size));
        LPCmodSettings.OSsettings.fanSpeed = 0;
        CHECK(bootReadXBlastOSSettings() && LPCmodSettings.OSsettings.fanSpeed == (isUserBank ? defaults.OSsettings.fanSpeed : 44));

        memcpy(before, flashMemory, sizeof(before));
        flashEraseCount                    = 0;
        LPCmodSettings.OSsettings.fanSpeed = 61;
        CHECK(SaveXBlastOSSettings()); // Doesn't prevent booting
        if (isUserBank) {
            CHECK(isOnlyChange(0, 0) && flashEraseCount == 0);
            Flash_SaveXBlastOSSettings();
            CHECK(finish() == FlashErrorcodes_WriteProtect);
            CHECK(isOnlyChange(0, 0) && flashEraseCount == 0);
        } else {
            CHECK(isOnlyChange(starts[i] + 192 * KB, 64 * KB) && flashEraseCount == 1);
            LPCmodSettings.OSsettings.fanSpeed = 0;
            CHECK(bootReadXBlastOSSettings() && LPCmodSettings.OSsettings.fanSpeed == 61);
        }
    }

    // Left there by an older version
    makeOSImage();
    startXenium(1, false);
    LPCmodSettings.OSsettings.fanSpeed = 44;
    Flash_XBlastOSBankFlash(image, 256 * KB, 0, false);
    CHECK(finish() == FlashErrorcodes_NoError);
    memcpy(image, &flashMemory[0x180000], 256 * KB);
    startXenium(3, false);
    memcpy(flashMemory, image, 256 * KB);
    memcpy(&defaults, &LPCmodSettings, sizeof(defaults));
    CHECK(bootReadXBlastOSSettings() && memcmp(&LPCmodSettings, &defaults, sizeof(defaults)) == 0);
    CHECK(memcmp(&LPCmodSettingsOrigFromFlash, &defaults, sizeof(defaults)) == 0 && Flash_getProgress().currentFlashOp == FlashOp_Idle);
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
    Xenium_selectBootBank(KILL_MOD); // For the other modchips on a 1.6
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
    SELECT("Flash menu", DrawChildTextMenu(TextMenuInit()));
    CHECK(contains(menusShown, "<Select flash bank>256KB bank 1;256KB bank 2;256KB bank 3;256KB bank 4;512KB bank 1;512KB bank 2;1MB bank;XBlast OS bank;"));
    CHECK(contains(menusShown, "XBlast settings;") && contains(menusShown, "LCD settings;") == false);
    SELECT("Flash menu|512KB bank 2", DrawChildTextMenu(TextMenuInit()));
    CHECK(contains(menusShown, "<Flash menu : 512KB bank 2>") && currentFlashBank == FlashBank_Xenium512Bank2);
    SELECT("XBlast settings", DrawChildTextMenu(TextMenuInit()));
    CHECK(contains(menusShown, "Quickboot : ;Power button boot : ;Eject button boot : ;Hide TSOP boot icon : ;TSOP BIOS name;Reset all settings;"));

    // Settings can't be saved in a user bank
    CHECK(contains(menusShown, "Not saved in this bank.") == false);
    SELECT("Tools", DrawChildTextMenu(TextMenuInit()));
    CHECK(contains(menusShown, "Save EEPROM to modchip;"));
    startXenium(3, false);
    SELECT("XBlast settings", DrawChildTextMenu(TextMenuInit()));
    CHECK(contains(menusShown, "<XBlast settings>Not saved in this bank.;Use C:\\XBlast\\xblast.cfg;"));
    SELECT("Tools", DrawChildTextMenu(TextMenuInit()));
    CHECK(contains(menusShown, "<Tools>Edit EEPROM content;"));
    SELECT("Tools|XBlast scripts", DrawChildTextMenu(TextMenuInit()));
    CHECK(contains(menusShown, "<XBlast scripts>") && contains(menusShown, "Save script to flash") == false && contains(menusShown, "Enable Boot script") == false);

    // Only what can be flashed
    startXenium(5, false);
    SELECT("Flash menu", DrawChildTextMenu(TextMenuInit()));
    CHECK(contains(menusShown, "<Select flash bank>256KB bank 1;256KB bank 2;256KB bank 4;512KB bank 1;XBlast OS bank;"));
    startXenium(5, true);
    SELECT("Flash menu", DrawChildTextMenu(TextMenuInit()));
    CHECK(contains(menusShown, "256KB bank 3;") && contains(menusShown, "1MB bank;") && contains(menusShown, "XBlast OS bank") == false);
    SELECT("XBlast settings", DrawChildTextMenu(TextMenuInit()));
    CHECK(contains(menusShown, "Reboot from Modchip;to edit these settings.;"));

    // Quickboot
    startXenium(1, false);
    CHECK(LPCmodSettings.OSsettings.activeBank == BNKOS && LPCmodSettings.OSsettings.altBank == BNKOS);
    for (int i = 0; i < BANK_COUNT; i++) {
        incrementActiveBank(text);
        CHECK(LPCmodSettings.OSsettings.activeBank == banks[i].bank && strcmp(text, xeniumBanks[i].name) == 0);
        CHECK(strcmp(LPCMod_LCDBankString(banks[i].bank), xeniumBanks[i].name) == 0);
    }
    incrementActiveBank(text);
    CHECK(LPCmodSettings.OSsettings.activeBank == BNKFULLTSOP);
    incrementActiveBank(text);
    CHECK(LPCmodSettings.OSsettings.activeBank == BNKOS);
    decrementActiveBank(text);
    decrementActiveBank(text);
    CHECK(LPCmodSettings.OSsettings.activeBank == FlashBank_Xenium1MBBank);
    startXenium(5, false);
    for (int i = 0; i < 3; i++) {
        incrementAltBank(text);
    }
    CHECK(LPCmodSettings.OSsettings.altBank == FlashBank_Xenium256Bank4); // Not ours
}

static void testScreen(void) {
    startTest("Xenium: flashing from the menu, and dumps");
    startXenium(1, false);
    makeOSImage();
    memcpy(before, flashMemory, sizeof(before));
    currentFlashBank = FlashBank_Xenium256Bank2;
    clearScreen();
    __real_FlashFileFromBuffer(image, 256 * KB, true);
    CHECK(contains(screen, "Confirm flash 256KB bank 2?") && contains(screen, "Flashing successful!!!"));
    CHECK(memcmp(&flashMemory[0x040000], image, 256 * KB) == 0 && isOnlyChange(0x040000, 256 * KB));

    memcpy(before, flashMemory, sizeof(before));
    currentFlashBank = FlashBank_NoBank;
    __real_FlashFileFromBuffer(image, 256 * KB, true);
    CHECK(contains(screen, "Cannot write to device.") && isOnlyChange(0, 0));

    CHECK(Flash_isBankEmpty(FlashBank_Xenium256Bank1) == false);
    memset(flashMemory, 0xFF, 256 * KB);
    CHECK(Flash_isBankEmpty(FlashBank_Xenium256Bank1) && xeniumBank == 1);
    CHECK(Flash_isBankEmpty(FlashBank_Xenium256Bank2) == false);

    formatDisk();
    for (int i = 0; i < BANK_COUNT; i++) {
        FlashBank bank = banks[i].bank;
        dumpBank(&bank);
    }
    FATXPartition *partition = FATXOpenDrive(0, 'E');
    FATXFILEINFO   file;
    CHECK(LoadFATXFile(partition, "\\XBlast\\bios\\512_2_1.bin", &file));
    CHECK(file.fileSize == 512 * KB && memcmp(file.buffer, &flashMemory[0x080000], 512 * KB) == 0);
    free(file.buffer);
    CHECK(LoadFATXFile(partition, "\\XBlast\\bios\\1mb_1.bin", &file));
    CHECK(file.fileSize == 1024 * KB && memcmp(file.buffer, flashMemory, 1024 * KB) == 0);
    free(file.buffer);
    CloseFATXPartition(partition);
}

static bool loadCFG(void) {
    _LPCmodSettings    loaded;
    _settingsPtrStruct pointers;

    setCFGFileTransferPtr(&loaded, &pointers);
    if (LPCMod_ReadCFGFromHDD(&loaded, &pointers) != 0) {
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
        LPCmodSettings.OSsettings.activeBank = banks[i].bank;
        LPCmodSettings.OSsettings.altBank    = BNKFULLTSOP;
        CHECK(LPCMod_SaveCFGToHDD() == 0);
        LPCmodSettings.OSsettings.activeBank = BNKOS;
        LPCmodSettings.OSsettings.altBank    = BNKOS;
        CHECK(loadCFG());
        CHECK(LPCmodSettings.OSsettings.activeBank == banks[i].bank && LPCmodSettings.OSsettings.altBank == BNKFULLTSOP);
    }

    fHasHardware = SYSCON_ID_V1;
    CHECK(loadCFG());
    CHECK(LPCmodSettings.OSsettings.activeBank == BNKOS);
    LPCmodSettings.OSsettings.activeBank = BNK256;
    CHECK(LPCMod_SaveCFGToHDD() == 0);
    fHasHardware = SYSCON_ID_XENIUM;
    CHECK(loadCFG());
    CHECK(LPCmodSettings.OSsettings.activeBank == BNKOS);
}

void testXenium(void) {
    testDetection();
    testFlashBanks();
    testProtection();
    testOSBank();
    testRegisters();
    testXeniumMenus();
    testScreen();
    testSettingsFile();
}
