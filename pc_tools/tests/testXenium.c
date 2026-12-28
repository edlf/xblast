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
#include "config.h"
#include "fakeFlash.h"
#include "fakes.h"
#include "lib/misc/crc32.h"
#include "md5.h"
#include "string.h"
#include "tests.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/modchip/BootLPCMod.h"
#include "xblast/modchip/Xenium.h"
#include "xblast/modchip/XeniumBanks.h"
#include "xblast/settings/xblastSettings.h"
#include "xblast/settings/xblastSettingsImportExport.h"
#include <stdlib.h>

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
    SELECT("Flash menu", ResetDrawChildTextMenu(TextMenuInit()));
    CHECK(contains(menusShown, "<Select flash bank>256KB bank 1;256KB bank 2;256KB bank 3;256KB bank 4;512KB bank 1;512KB bank 2;1MB bank;XBlast OS bank;"));
    CHECK(contains(menusShown, "XBlast settings;") && contains(menusShown, "LCD settings;") == false);
    SELECT("Flash menu|512KB bank 2", ResetDrawChildTextMenu(TextMenuInit()));
    CHECK(contains(menusShown, "<Flash menu : 512KB bank 2>") && currentFlashBank == FlashBank_Xenium512Bank2);
    SELECT("XBlast settings", ResetDrawChildTextMenu(TextMenuInit()));
    CHECK(contains(menusShown, "Quickboot : ;Power button boot : ;Eject button boot : ;Hide TSOP boot icon : ;TSOP BIOS name;Reset all settings;"));

    // Settings can't be saved in a user bank
    CHECK(contains(menusShown, "Not saved in this bank.") == false);
    SELECT("Tools", ResetDrawChildTextMenu(TextMenuInit()));
    CHECK(contains(menusShown, "Save EEPROM to modchip;"));
    startXenium(3, false);
    SELECT("XBlast settings", ResetDrawChildTextMenu(TextMenuInit()));
    CHECK(contains(menusShown, "<XBlast settings>Not saved in this bank.;Use C:\\XBlast\\xblast.cfg;"));
    SELECT("Tools", ResetDrawChildTextMenu(TextMenuInit()));
    CHECK(contains(menusShown, "<Tools>Edit EEPROM content;"));
    SELECT("Tools|XBlast scripts", ResetDrawChildTextMenu(TextMenuInit()));
    CHECK(contains(menusShown, "<XBlast scripts>") && contains(menusShown, "Save script to flash") == false && contains(menusShown, "Enable Boot script") == false);

    // Only what can be flashed
    startXenium(5, false);
    SELECT("Flash menu", ResetDrawChildTextMenu(TextMenuInit()));
    CHECK(contains(menusShown, "<Select flash bank>256KB bank 1;256KB bank 2;256KB bank 4;512KB bank 1;XBlast OS bank;"));
    startXenium(5, true);
    SELECT("Flash menu", ResetDrawChildTextMenu(TextMenuInit()));
    CHECK(contains(menusShown, "256KB bank 3;") && contains(menusShown, "1MB bank;") && contains(menusShown, "XBlast OS bank") == false);
    SELECT("XBlast settings", ResetDrawChildTextMenu(TextMenuInit()));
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

// Fills the 4 blocks of 256KB. Uppercase: a BIOS starts there, lowercase: rest of a BIOS, '.': empty, '?': starts in another way.
// The same letter gives the same content.
static void fillBlocks(const char *content) {
    for (int block = 0; block < 4; block++) {
        unsigned char *data = &flashMemory[block * 256 * KB];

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
static bool isKnown(const char *expected) {
    char text[20] = "";

    for (int i = 0; i < BANK_COUNT; i++) {
        if (XeniumBanks_hasBIOS(banks[i].bank)) {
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
static bool isReported(const char *expected) {
    const unsigned char bank = xeniumBank;

    memcpy(before, flashMemory, sizeof(before));
    XeniumBanks_scan();
    CHECK(xeniumBank == bank && isOnlyChange(0, 0));
    return isKnown(expected);
}

static bool isNamed(FlashBank bank, const char *expected) {
    const char *name = XeniumBanks_getName(bank);

    return name != NULL && strcmp(name, expected) == 0;
}

// A digit for each block: how many of them the BIOS uses. The size is the one of the whole settings.
static void savePrometheOS(unsigned char minor, unsigned int size, const char *slots) {
    unsigned char     *data      = &flashMemory[0x1F8000];
    const unsigned int entrySize = minor >= 4 ? 68 : 44;
    unsigned int       state     = 0xFFFFFFFF;

    memset(data, 0xFF, 8 * KB);
    memset(data, 0x00, size);
    data[4] = 1;
    data[5] = minor;
    for (int i = 0; i < 4; i++) {
        data[8 + i * entrySize + 1] = slots[i] - '0';
        sprintf((char *)&data[8 + i * entrySize + (minor >= 4 ? 4 : 2)], "BIOS number %d with a long name", i);
    }
    data[size - 1] = 0x33;
    for (int i = 4; i < size; i++) {
        state = crc32update(state, data[i]);
    }
    state = ~state;
    memcpy(data, &state, 4);
}

static void saveXeniumOS(const char *items) {
    char         *data = (char *)&flashMemory[0x1FC000];
    char         *text = &data[37];
    unsigned char hash[16];
    unsigned int  size;
    MD5_CTX       md5;

    memset(data, 0xFF, 16 * KB);
    sprintf(text, "DefaultBank=0\nConfigVersion=200\nFlashBank1Used=1\n%sFTPEnabled=1\nEepromValid=0\nEeprom=", items);
    size = strlen(text);
    memset(&text[size], '0', 512);
    text[size + 512] = '\n';
    size += 513;
    MD5Init(&md5);
    MD5Update(&md5, (unsigned char *)text, size);
    MD5Final(hash, &md5);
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
            CHECK(XeniumBanks_getName(FlashBank_Xenium256Bank1) == NULL);
        }
    }

    // Never the one we run from
    startXenium(3, false);
    fillBlocks("ABCd");
    CHECK(isReported("458"));
    fillBlocks("AA..");
    CHECK(isReported("4"));
    CHECK(XeniumBanks_hasBIOS(FlashBank_OSBank) == false && XeniumBanks_hasBIOS(XENIUM_BANK_FLAG | 2) == false);

    // Can't look while something is being flashed
    startXenium(3, false);
    fillBlocks("A...");
    Flash_forceUserAbort();
    XeniumBanks_scan();
    CHECK(XeniumBanks_hasBIOS(FlashBank_Xenium256Bank2) && XeniumBanks_hasBIOS(FlashBank_Xenium256Bank1) == false);
    Flash_freeFlashFSM();
}

static void testFlashedBanks(void) {
    static const struct {
        const char *content;
        FlashBank   bank;
        const char *expected;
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
        XeniumBanks_scan();
        CHECK(flashBank(tests[i].bank, 256 * KB) == FlashErrorcodes_NoError);
        CHECK(isKnown(tests[i].expected));
        CHECK(isReported(tests[i].expected)); // Same thing once restarted
    }

    // The old names are gone, not the other ones
    startXenium(1, false);
    fillBlocks("AbCD");
    savePrometheOS(6, 1553, "2011");
    XeniumBanks_scan();
    CHECK(flashBank(FlashBank_Xenium256Bank3, 256 * KB) == FlashErrorcodes_NoError);
    CHECK(isKnown("567") && XeniumBanks_getName(FlashBank_Xenium256Bank3) == NULL);
    CHECK(isNamed(FlashBank_Xenium512Bank1, "BIOS number 0 with a") && isNamed(FlashBank_Xenium256Bank4, "BIOS number 3 with a"));
    CHECK(flashBank(FlashBank_Xenium256Bank1, 256 * KB) == FlashErrorcodes_NoError);
    CHECK(XeniumBanks_hasBIOS(FlashBank_Xenium256Bank1) && XeniumBanks_getName(FlashBank_Xenium512Bank1) == NULL);

    // Refused, nothing was flashed
    CHECK(flashBank(FlashBank_NoBank, 256 * KB) != FlashErrorcodes_NoError);
    CHECK(XeniumBanks_hasBIOS(FlashBank_Xenium256Bank1) && isNamed(FlashBank_Xenium256Bank4, "BIOS number 3 with a"));
}

static void eraseFromMenu(FlashBank bank) {
    memcpy(before, flashMemory, sizeof(before));
    clearScreen();
    eraseBank(&bank);
    CHECK(xeniumBank == 1 || xeniumBank == 3);
}

static bool isErased(unsigned int start, unsigned int size) {
    for (unsigned int i = 0; i < size; i++) {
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
        XeniumBanks_scan();
        eraseFromMenu(banks[i].bank);
        CHECK(contains(screen, "Erasing successful!!!") && contains(screen, "Flashing") == false);
        CHECK(isErased(banks[i].start, banks[i].size) && isOnlyChange(banks[i].start, banks[i].size));
        CHECK(XeniumBanks_hasBIOS(banks[i].bank) == false);

        // Nothing left to erase
        flashEraseCount = 0;
        eraseFromMenu(banks[i].bank);
        CHECK(contains(screen, "Erasing successful!!!") && flashEraseCount == 0 && isOnlyChange(0, 0));
    }

    static const struct {
        const char *content;
        FlashBank   bank;
        const char *expected;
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
        XeniumBanks_scan();
        eraseFromMenu(tests[i].bank);
        CHECK(isKnown(tests[i].expected));
        CHECK(isReported(tests[i].expected)); // Same thing once restarted
    }

    // The bank of the power button is trusted, but not once it's empty. The setting is still there after a restart.
    for (int isXBE = 0; isXBE <= 1; isXBE++) {
        startXenium(1, isXBE);
        fillBlocks("ABcd");
        XeniumBanks_scan();
        CHECK(XeniumBanks_isInMenu(FlashBank_Xenium256Bank3) && XeniumBanks_isInMenu(FlashBank_Xenium256Bank4) == false);
        LPCmodSettings.OSsettings.activeBank = FlashBank_Xenium256Bank4;
        CHECK(XeniumBanks_isInMenu(FlashBank_Xenium256Bank4) && XeniumBanks_hasBIOS(FlashBank_Xenium256Bank4) == false);
        LPCmodSettings.OSsettings.activeBank = FlashBank_Xenium512Bank2;
        CHECK(XeniumBanks_isInMenu(FlashBank_Xenium512Bank2) && XeniumBanks_isInMenu(FlashBank_Xenium256Bank4) == false);
        eraseFromMenu(FlashBank_Xenium512Bank2);
        for (int restart = 0; restart <= 1; restart++) {
            for (int i = 0; i < BANK_COUNT; i++) {
                CHECK(XeniumBanks_isInMenu(banks[i].bank) == (banks[i].value == 3 || banks[i].value == 4));
            }
            XeniumBanks_scan();
        }
        // Only one half
        fillBlocks("ABCd");
        eraseFromMenu(FlashBank_Xenium256Bank4);
        CHECK(XeniumBanks_isInMenu(FlashBank_Xenium512Bank2) == false);
        XeniumBanks_scan();
        CHECK(XeniumBanks_isInMenu(FlashBank_Xenium512Bank2) == false && XeniumBanks_isInMenu(FlashBank_Xenium256Bank3));
    }

#ifdef DEV_FEATURES
    startXenium(1, true);
    fillBlocks("Ab..");
    flashMemory[0x0C1234] = 0x12;
    XeniumBanks_scan();
    memcpy(before, flashMemory, sizeof(before));
    clearScreen();
    XeniumBanks_print();
    CHECK(contains(screen, "Checked:1  Power button:87  XBE:1") && contains(screen, "3 empty  1MB:0  256KB:0\n"));
    CHECK(contains(screen, "1MB:1 @01234=12  256KB:1 @01234=12\n") && contains(screen, "512KB bank 2: menu:0 BIOS:0 list:0 in use:0"));
    CHECK(xeniumBank == 1 && isOnlyChange(0, 0));
#endif

    // What the question says
    startXenium(1, false);
    fillBlocks("AbCD");
    savePrometheOS(6, 1553, "2011");
    XeniumBanks_scan();
    LPCmodSettings.OSsettings.activeBank = FlashBank_Xenium512Bank1;
    LPCmodSettings.OSsettings.altBank    = FlashBank_Xenium256Bank3;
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
    CHECK(XeniumBanks_getName(FlashBank_Xenium256Bank4) == NULL);

    // Never the one we run from, or what isn't a user bank
    startXenium(3, false);
    fillBlocks("ABCD");
    static const FlashBank refused[] = {FlashBank_Xenium256Bank1, FlashBank_Xenium512Bank1, FlashBank_Xenium1MBBank, FlashBank_OSBank,
                                        FlashBank_NoBank, FlashBank_FullTSOPBank, FlashBank_512Bank, FlashBank_256Bank, XENIUM_BANK_FLAG | 1, XENIUM_BANK_FLAG | 2, XENIUM_BANK_FLAG | 10};
    for (int i = 0; i < sizeof(refused) / sizeof(refused[0]); i++) {
        eraseFromMenu(refused[i]);
        CHECK(screen[0] == '\0' && isOnlyChange(0, 0));
        switchOSBank(refused[i]);
        Flash_eraseUserBank(refused[i]);
        CHECK(finish() == FlashErrorcodes_WriteProtect && isOnlyChange(0, 0));
    }
    eraseFromMenu(FlashBank_Xenium256Bank2);
    CHECK(isErased(0x040000, 256 * KB) && isOnlyChange(0x040000, 256 * KB));

    // Also when the banks can't be checked: what was erased since is still known
    startXenium(1, true);
    fillBlocks("AbCd");
    XeniumBanks_scan();
    eraseFromMenu(FlashBank_Xenium512Bank2);
    Flash_forceUserAbort();
    XeniumBanks_scan();
    CHECK(isKnown("37"));
    Flash_freeFlashFSM();
    startXenium(3, false);

    // Two steps, without writing
    unsigned int steps = 0;
    fillBlocks("ABCD");
    switchOSBank(FlashBank_Xenium256Bank2);
    Flash_eraseUserBank(FlashBank_Xenium256Bank2);
    for (int i = 0; i < 50000000 && Flash_getProgress().currentFlashOp != FlashOp_Completed; i++) {
        Flash_executeFlashFSM();
        steps |= 1u << Flash_getProgress().currentFlashOp;
    }
    CHECK(steps == (1u << FlashOp_EraseInProgress | 1u << FlashOp_VerifyInProgress | 1u << FlashOp_Completed));
    Flash_freeFlashFSM();
    CHECK(isErased(0x040000, 256 * KB));

    // Flashing after an erase
    makeOSImage();
    CHECK(flashBank(FlashBank_Xenium256Bank2, 256 * KB) == FlashErrorcodes_NoError);
    CHECK(memcmp(&flashMemory[0x040000], image, 256 * KB) == 0 && XeniumBanks_hasBIOS(FlashBank_Xenium256Bank2));
}

static void testPrometheOS(void) {
    static const struct {
        unsigned char minor;
        unsigned int  size;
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
        CHECK(XeniumBanks_getName(FlashBank_Xenium256Bank1) == NULL);

        flashMemory[0x1F8000 + versions[i].size - 1] ^= 1;
        CHECK(isReported("3578") && XeniumBanks_getName(FlashBank_Xenium512Bank1) == NULL);
    }

    startXenium(1, false);
    fillBlocks("Abcd");
    savePrometheOS(6, 1553, "4000");
    CHECK(isReported("9") && isNamed(FlashBank_Xenium1MBBank, "BIOS number 0 with a"));

    // Not known by PrometheOS
    fillBlocks("AbC.");
    savePrometheOS(6, 1553, "2000");
    CHECK(isReported("57") && XeniumBanks_getName(FlashBank_Xenium256Bank3) == NULL);
    // Copy left behind by PrometheOS when it moves a bank
    fillBlocks("A.BA");
    savePrometheOS(6, 1553, "0011");
    CHECK(isReported("356"));
    fillBlocks("AA..");
    savePrometheOS(6, 1553, "0100");
    CHECK(isReported("4"));

    // Flashed over since
    fillBlocks("AB..");
    savePrometheOS(6, 1553, "2000");
    CHECK(isReported("34") && XeniumBanks_getName(FlashBank_Xenium512Bank1) == NULL);
    fillBlocks("Ab..");
    savePrometheOS(6, 1553, "1000");
    CHECK(isReported("37"));
    fillBlocks("....");
    CHECK(isReported("") && XeniumBanks_getName(FlashBank_Xenium256Bank1) == NULL);

    // Sizes that don't exist
    fillBlocks("ABCD");
    savePrometheOS(6, 1553, "3209");
    CHECK(isReported("3456") && XeniumBanks_getName(FlashBank_Xenium256Bank1) == NULL);
    // Its version isn't supported
    savePrometheOS(1, 322, "1111");
    CHECK(isReported("3456") && XeniumBanks_getName(FlashBank_Xenium256Bank1) == NULL);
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
        CHECK(XeniumBanks_isInMenu(FlashBank_Xenium512Bank2) == false);
        savePrometheOS(6, 1553, "1020"); // Still listed after erasing it
        CHECK(isReported("3"));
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
    CHECK(XeniumBanks_getName(FlashBank_Xenium256Bank3) == NULL);

    // The one that is installed. The settings of the other can be older.
    savePrometheOS(6, 1553, "1000");
    CHECK(isReported("3578") && XeniumBanks_getName(FlashBank_Xenium512Bank1) == NULL);
    memset(&flashMemory[0x1F8000], 0x63, 16 * KB);

    saveXeniumOS(items);
    flashMemory[0x1FC000 + 60] ^= 1;
    CHECK(isReported("3578") && XeniumBanks_getName(FlashBank_Xenium512Bank1) == NULL);
    memset(&flashMemory[0x1FC000], 0xFF, 16 * KB);
    CHECK(isReported("3578"));
    memset(&flashMemory[0x1FC000], 0x00, 16 * KB);
    CHECK(isReported("3578"));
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
    testBankContent();
    testFlashedBanks();
    testErase();
    testPrometheOS();
    testStickyRecovery();
    testXeniumOS();
    testSettingsFile();
}
