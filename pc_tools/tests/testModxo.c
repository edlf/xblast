// SPDX-License-Identifier: GPL-2.0-or-later

#include "BootFATX.h"
#include "FlashDriver.h"
#include "FlashLowLevel.h"
#include "FlashMenuActions.h"
#include "FlashUi.h"
#include "LEDMenuActions.h"
#include "MenuActions.h"
#include "MenuInits.h"
#include "ModchipMenuActions.h"
#include "fakeFlash.h"
#include "fakes.h"
#include "flashImage.h"
#include "lib/misc/crc32.h"
#include "string.h"
#include "tests.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/modchip/ModchipBanks.h"
#include "xblast/modchip/ModchipControl.h"
#include "xblast/modchip/Modxo.h"
#include "xblast/modchip/UserBanks.h"
#include "xblast/settings/xblastSettings.h"
#include "xblast/settings/xblastSettingsImportExport.h"
#include <stdlib.h>

#define KB 1024
#define MB (1024 * KB)

#define MAIN_START 0x40000

void           __real_FlashFileFromBuffer(const uint8_t* buffer, uint32_t size, bool askConfirm);

static uint8_t before[MAX_FLASH_SIZE];

// Goes through the real detection
static void    startModxo(uint8_t bootBank, uint32_t size, bool isXBE) {
    resetXbox(NO_MODCHIP, isXBE);
    resetModxoFlash(bootBank, size);
    Flash_Init();
    identifyModchipHardware();
    CHECK(isModxo() && modxoBank == bootBank);

    populateSettingsStructWithDefault(&xblastSettings);
    memcpy(&savedSettings, &xblastSettings, sizeof(xblastSettings));
    memcpy(before, flashMemory, size);
}

// Nothing changed out of this range
static bool isOnlyChange(uint32_t start, uint32_t size) {
    return memcmp(flashMemory, before, start) == 0 &&
           memcmp(&flashMemory[start + size], &before[start + size], flash.size - start - size) == 0;
}

static FlashErrorcodes flashBank(FlashBank bank, uint32_t size) {
    memcpy(before, flashMemory, flash.size);
    switchOSBank(bank);
    Flash_startWritingUserBank(image, size, bank);
    return finishFlash();
}

static FlashErrorcodes flashOS(FlashBank bank) {
    memcpy(before, flashMemory, flash.size);
    switchOSBank(bank);
    Flash_startWritingOS(image, 256 * KB, bank, false);
    return finishFlash();
}

static bool isDetectedWith(uint8_t bootBank, uint32_t size, bool isTSOP) {
    resetXbox(NO_MODCHIP, false);
    resetModxoFlash(bootBank, size);
    flash.isTSOP = isTSOP;
    CHECK(Modxo_isDetected());
    const bool isUsable = Modxo_init();
    CHECK(modxoBank == bootBank);
    return isUsable;
}

static void testDetection(void) {
    startTest("Modxo: detection");
    startModxo(0x01, 2 * MB, false);
    CHECK(strcmp(getModchipName(), "Modxo") == 0 && isXenium() == false);
    CHECK(Flash_ReadDeviceInfo() && flashDevice.type.size == 2 * MB && isOnlyChange(0, 0));
    CHECK(isXBlastCompatible() == false && isLCDSupported() && isXecuter3() == false);

    CHECK(isDetectedWith(0x43, 4 * MB, false));
    CHECK(isDetectedWith(0x01, 2 * MB, true) == false); // The bank register does nothing
    CHECK(isDetectedWith(0xC0, 2 * MB, true) == false); // Started from the TSOP by the menu
    CHECK(isDetectedWith(0x00, 2 * MB, false) == false);
    CHECK(isDetectedWith(0x01, 0, true) == false);
    CHECK(isDetectedWith(0x01, 3 * MB, false) == false);

    resetXbox(NO_MODCHIP, false);
    resetXeniumFlash(1);
    Flash_Init();
    identifyModchipHardware();
    CHECK(isXenium() && isModxo() == false);
}

static void testBankTable(void) {
    static const struct {
        uint32_t size;
        int      count;
    } sizes[] = {
        { 1 * MB,  0},
        { 2 * MB,  7},
        { 4 * MB, 14},
        { 8 * MB, 21},
        {16 * MB, 28},
    };

    startTest("Modxo: user banks of each flash size");
    for (int i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        startModxo(0x01, sizes[i].size, false);
        CHECK(getUserBankCount() == sizes[i].count);
        for (int j = 0; j < getUserBankCount(); j++) {
            const UserBank* bank = getUserBank(j);

            CHECK(bank->start >= 1 * MB && bank->start + bank->size <= flash.size && bank->start % bank->size == 0);
            CHECK(findUserBank(bank->bank) == bank && findUserBankByCFGName(bank->cfgName) == bank && isTSOPBank(bank->bank) == false);
            CHECK(UserBanks_find(bank->start, bank->size) == j && getModchipBankSize(bank->bank) == bank->size);
            switchOSBank(bank->bank);
            CHECK(FlashLowLevel_ReadByte(0) == (uint8_t)(bank->start / (64 * KB)));
            CHECK(FlashLowLevel_ReadByte(bank->size - 1) == (uint8_t)((bank->start + bank->size - 1) / (64 * KB)));
            switchOSBank(FlashBank_OSBank);
        }
        UserBanks_scan();
        CHECK(modxoBank == 0x01);
    }

    // The ones that this chip doesn't have
    startModxo(0x01, 2 * MB, false);
    switchOSBank(MODXO_256KB_BANK(5));
    CHECK(modxoBank == 0x01 && isBankOfThisModchip(MODXO_256KB_BANK(5)) == false && isBankOfThisModchip(MODXO_256KB_BANK(4)));
}

static void testStartBank(void) {
    startTest("Modxo: the bank XBlast OS was started from");
    startModxo(0x01, 4 * MB, false);
    CHECK(getStartUserBank() == NULL && isUsedByOS(FlashBank_ModxoMain) && areSettingsInFlash());
    CHECK(strcmp(getModchipBankName(FlashBank_OSBank), "Main bank") == 0);
    startModxo(0x05, 4 * MB, false);
    CHECK(getStartUserBank() == findUserBank(MODXO_256KB_BANK(2)) && areSettingsInFlash() == false);
    CHECK(isUsedByOS(MODXO_512KB_BANK(1)) && isUsedByOS(MODXO_1MB_BANK(1)) && isUsedByOS(MODXO_256KB_BANK(1)) == false && isUsedByOS(FlashBank_ModxoMain) == false);
    startModxo(0x05, 4 * MB, true);
    CHECK(getStartUserBank() == NULL && isUsedByOS(MODXO_256KB_BANK(2)) == false && areSettingsInFlash() == false);
    startModxo(0x02, 4 * MB, false); // Where PrometheOS is
    CHECK(getStartUserBank() == NULL && isUsedByOS(FlashBank_ModxoMain) == false && areSettingsInFlash() == false);
}

static void testFlashBanks(void) {
    startTest("Modxo: flashing each bank, without changing anything else");
    makeOSImage();
    startModxo(0x01, 4 * MB, false);
    for (int i = 0; i < getUserBankCount(); i++) {
        const UserBank* bank = getUserBank(i);

        memset(&flashMemory[1 * MB], 0x5A, 3 * MB);
        flashEraseCount = 0;
        CHECK(flashBank(bank->bank, 256 * KB) == FlashErrorcodes_NoError);
        for (uint32_t done = 0; done < bank->size; done += 256 * KB) {
            CHECK(memcmp(&flashMemory[bank->start + done], image, 256 * KB) == 0);
        }
        CHECK(isOnlyChange(bank->start, bank->size) && modxoBank == 0x01);
        CHECK(flashEraseCount == bank->size / MODXO_SECTOR_SIZE);
        if (bank->size < 1 * MB) {
            CHECK(flashBank(bank->bank, bank->size * 2) == FlashErrorcodes_FileSizeError);
        }

        // Nothing to do the second time
        flashEraseCount = 0;
        CHECK(flashBank(bank->bank, 256 * KB) == FlashErrorcodes_NoError && flashEraseCount == 0);

        CHECK(canEraseBank(bank->bank));
        switchOSBank(bank->bank);
        Flash_startErasing(bank->bank);
        CHECK(finishFlash() == FlashErrorcodes_NoError && isOnlyChange(bank->start, bank->size));
        for (uint32_t j = 0; j < bank->size; j++) {
            if (flashMemory[bank->start + j] != 0xFF) {
                CHECK(false);
                break;
            }
        }
    }
}

static void testProtection(void) {
    static const FlashBank others[] = {FlashBank_NoBank, FlashBank_FullTSOPBank, FlashBank_SplitTSOP0Bank, FlashBank_512Bank, FlashBank_256Bank,
                                       FlashBank_Xenium256Bank1, FlashBank_XeniumMain, FlashBank_XeniumRecovery, FlashBank_ModxoMain, MODXO_256KB_BANK(9)};
    uint8_t                sector[MODXO_SECTOR_SIZE];

    startTest("Modxo: its firmware and XBlast OS are never overwritten");
    makeOSImage();
    for (int isXBE = 0; isXBE <= 1; isXBE++) {
        startModxo(0x04, 4 * MB, isXBE);
        for (int i = 0; i < sizeof(others) / sizeof(others[0]); i++) {
            CHECK(flashBank(others[i], 256 * KB) == FlashErrorcodes_WriteProtect);
            CHECK(isOnlyChange(0, 0) && modxoBank == 0x04);
        }
    }
    CHECK(flashBank(FlashBank_OSBank, 256 * KB) == FlashErrorcodes_WriteProtect && isOnlyChange(0, 0)); // The BIOS that started the XBE

    startModxo(0x04, 4 * MB, false);
    CHECK(flashBank(MODXO_512KB_BANK(1), 256 * KB) == FlashErrorcodes_WriteProtect && isOnlyChange(0, 0));
    CHECK(flashBank(MODXO_1MB_BANK(1), 256 * KB) == FlashErrorcodes_WriteProtect && isOnlyChange(0, 0));
    CHECK(flashBank(MODXO_256KB_BANK(2), 256 * KB) == FlashErrorcodes_NoError);

    // Whatever is asked. The first one is Modxo, the others have a part of it, or are out of the flash.
    startModxo(0x04, 4 * MB, false);
    memset(sector, 0, sizeof(sector));
    static const uint8_t registerValues[] = {0x00, 0x40, 0x80, 0x10, 0x48, 0x84, 0xC0, 0xFF};
    for (int i = 0; i < sizeof(registerValues); i++) {
        modxoBank = registerValues[i];
        Modxo_eraseSector(0);
        Modxo_writeSector(0, sector);
        CHECK(Modxo_isBusy() == false);
    }
    modxoBank = 0x05;
    Modxo_eraseSector(256 * KB); // The next bank
    Modxo_writeSector(256 * KB, sector);
    FlashLowLevel_EraseChip();
    FlashLowLevel_EraseBlock(0);
    FlashLowLevel_WriteByte(0, 0);
    CHECK(Modxo_isBusy() == false && isOnlyChange(0, 0));

    // The bank to flash wasn't selected
    startModxo(0x01, 4 * MB, false);
    Flash_startWritingUserBank(image, 256 * KB, MODXO_256KB_BANK(1));
    CHECK(finishFlash() == FlashErrorcodes_WriteProtect && isOnlyChange(0, 0));
}

static void testBrokenFlash(void) {
    startTest("Modxo: errors of the flash chip");
    makeOSImage();
    for (int staysBusy = 0; staysBusy <= 1; staysBusy++) {
        startModxo(0x01, 4 * MB, false);
        flash.readTime  = 1;
        flash.staysBusy = staysBusy;
        flash.stuckByte = 1 * MB + 5000;
        CHECK(flashBank(MODXO_256KB_BANK(1), 256 * KB) == FlashErrorcodes_FailedErase && isOnlyChange(1 * MB, 256 * KB));

        startModxo(0x01, 4 * MB, false);
        flash.readTime   = 1;
        flash.staysBusy  = staysBusy;
        flash.brokenByte = 1 * MB + 5000;
        CHECK(flashBank(MODXO_256KB_BANK(1), 256 * KB) != FlashErrorcodes_NoError && isOnlyChange(1 * MB, 256 * KB));
    }
}

static void testMainBank(void) {
    static uint8_t chip[2 * MB];

    startTest("Modxo: XBlast OS in the main bank, with its settings");
    for (int i = 0; i < 3; i++) { // From a user bank, from the XBE, and an update
        const uint8_t   bootBank = i == 2 ? 0x01 : 0x06;
        const FlashBank bank     = i == 2 ? FlashBank_OSBank : FlashBank_ModxoMain;

        makeOSImage();
        startModxo(bootBank, 2 * MB, i == 1);
        xblastSettings.OSsettings.fanSpeed = 44;
        CHECK(flashOS(bank) == FlashErrorcodes_NoError);
        CHECK(modxoBank == bootBank && isOnlyChange(MAIN_START, 256 * KB));
        CHECK(memcmp(&flashMemory[MAIN_START], image, 150 * KB) == 0 && memcmp(&flashMemory[MAIN_START + 255 * KB], &image[255 * KB], KB) == 0);

        // What it does once started from there
        memcpy(chip, flashMemory, sizeof(chip));
        startModxo(0x01, 2 * MB, false);
        memcpy(flashMemory, chip, sizeof(chip));
        memcpy(before, chip, sizeof(chip));
        CHECK(bootReadXBlastOSSettings() && xblastSettings.OSsettings.fanSpeed == 44);
        xblastSettings.OSsettings.fanSpeed = 61;
        flashEraseCount                    = 0;
        CHECK(SaveXBlastOSSettings() && flashEraseCount == 1 && isOnlyChange(MAIN_START, 0) == false && isOnlyChange(MAIN_START + 150 * KB, 105 * KB));
        xblastSettings.OSsettings.fanSpeed = 20;
        CHECK(bootReadXBlastOSSettings() && xblastSettings.OSsettings.fanSpeed == 61);
    }

    // Only a valid image
    startModxo(0x04, 2 * MB, false);
    makeOSImage();
    image[1000] ^= 1;
    CHECK(flashOS(FlashBank_ModxoMain) == FlashErrorcodes_MD5Mismatch && isOnlyChange(0, 0));

    // Settings are never saved in a user bank
    xblastSettings.OSsettings.fanSpeed = 50;
    CHECK(SaveXBlastOSSettings());
    Flash_startSavingSettings();
    CHECK(finishFlash() == FlashErrorcodes_WriteProtect && isOnlyChange(0, 0));

    // Always asks
    makeOSImage();
    currentFlashBank = FlashBank_ModxoMain;
    isDialogRefused  = true;
    clearScreen();
    __real_FlashFileFromBuffer(image, 256 * KB, false);
    CHECK(contains(screen, "to the main bank?") && contains(screen, "PrometheOS or your BIOS!") && isOnlyChange(0, 0));
    isDialogRefused = false;
    clearScreen();
    __real_FlashFileFromBuffer(image, 256 * KB, false);
    CHECK(contains(screen, "Flashing successful") && isOnlyChange(MAIN_START, 256 * KB) && isOnlyChange(0, 0) == false && modxoBank == 0x04);
}

static void testBoot(void) {
    startTest("Modxo: bank to boot");
    startModxo(0x01, 4 * MB, false);
    for (int i = 0; i < getUserBankCount(); i++) {
        const UserBank* bank  = getUserBank(i);
        const uint8_t   value = bank->start / bank->size + (bank->size == 512 * KB ? 0x40 : bank->size == 1 * MB ? 0x80
                                                                                                                 : 0);

        Modxo_selectBootBank(bank->bank);
        CHECK(modxoBank == value);
    }
    Modxo_selectBootBank(FlashBank_FullTSOPBank);
    CHECK(modxoBank == 0xC0);
    Modxo_selectBootBank(FlashBank_SplitTSOP1Bank);
    CHECK(modxoBank == 0xC0);
    startModxo(0x05, 4 * MB, true); // Back to the BIOS that started the XBE
    Modxo_selectBootBank(FlashBank_OSBank);
    CHECK(modxoBank == 0x05);
}

static void testModxoMenus(void) {
    char text[MENUCAPTIONSIZE + 1];

    startTest("Modxo: menus");
    startModxo(0x01, 2 * MB, false);
    SELECT("Flash menu", ResetDrawChildTextMenu(TextMenuInit()));
    CHECK(contains(menusShown, "<Select Modxo flash bank>256KB bank 1;256KB bank 2;256KB bank 3;256KB bank 4;512KB bank 1;512KB bank 2;1MB bank 1;Main bank, in use;"));
    CHECK(contains(menusShown, "Recovery bank") == false && contains(menusShown, "Boot settings;"));
    SELECT("Flash menu|512KB bank 2", ResetDrawChildTextMenu(TextMenuInit()));
    CHECK(contains(menusShown, "<Flash menu : 512KB bank 2>") && contains(menusShown, "Erase bank") && currentFlashBank == MODXO_512KB_BANK(2));

    startModxo(0x05, 2 * MB, false);
    SELECT("Flash menu", ResetDrawChildTextMenu(TextMenuInit()));
    CHECK(contains(menusShown, "<Select Modxo flash bank>256KB bank 1;256KB bank 2, in use;256KB bank 3;256KB bank 4;512KB bank 2;Main bank;"));
    SELECT("Flash menu|Main bank", ResetDrawChildTextMenu(TextMenuInit()));
    CHECK(contains(menusShown, "<Flash menu : Main bank>") && contains(menusShown, "Erase bank") == false && currentFlashBank == FlashBank_ModxoMain);
    startModxo(0x05, 2 * MB, true);
    SELECT("Flash menu", ResetDrawChildTextMenu(TextMenuInit()));
    CHECK(contains(menusShown, "1MB bank 1;Main bank;") && contains(menusShown, "in use") == false);

    // Quickboot
    startModxo(0x01, 4 * MB, false);
    CHECK(xblastSettings.OSsettings.activeBank == BNKOS);
    for (int i = 0; i < 14; i++) {
        incrementActiveBank(text);
        CHECK(xblastSettings.OSsettings.activeBank == modxoBanks[i].bank && strcmp(text, modxoBanks[i].name) == 0);
    }
    incrementActiveBank(text);
    CHECK(xblastSettings.OSsettings.activeBank == BNKFULLTSOP);
    incrementActiveBank(text);
    CHECK(xblastSettings.OSsettings.activeBank == BNKOS);

    formatDisk();
    FlashBank      bank = MODXO_512KB_BANK(4);
    FATXPartition* partition;
    FATXFILEINFO   file;
    SELECT("E:|Save in \\XBlast\\bios", dumpBank(&bank));
    partition = FATXOpenDrive(0, 'E');
    CHECK(LoadFATXFile(partition, "\\XBlast\\bios\\512_4_1.bin", &file));
    CHECK(file.fileSize == 512 * KB && memcmp(file.buffer, &flashMemory[0x280000], 512 * KB) == 0 && modxoBank == 0x01);
    free(file.buffer);
    CloseFATXPartition(partition);
}

// A BIOS that has nothing else in its bank
static void addBIOS(uint32_t start, uint32_t size) {
    static const uint8_t startupTable[] = {0x09, 0x00, 0x00, 0xFF, 0x08, 0x00, 0x00, 0xFF};

    for (uint32_t i = 0; i < size; i++) {
        flashMemory[start + i] = ((i * 7 + (i >> 8) * (3 + (start + i) / (256 * KB))) | 0x40) & 0x7F;
    }
    memcpy(&flashMemory[start], startupTable, sizeof(startupTable));
}

static const char* getBanksInMenu(void) {
    static char text[1000];

    text[0] = '\0';
    for (int i = 0; i < getUserBankCount(); i++) {
        if (UserBanks_isInMenu(getUserBank(i)->bank)) {
            sprintf(&text[strlen(text)], "%s;", getUserBank(i)->name);
        }
    }
    return text;
}

static void testBankContent(void) {
    startTest("Modxo: finding the banks that have a BIOS");
    startModxo(0x01, 8 * MB, false);
    memset(&flashMemory[1 * MB], 0xFF, 7 * MB);
    UserBanks_scan();
    CHECK(strcmp(getBanksInMenu(), "") == 0 && modxoBank == 0x01);

    addBIOS(0x140000, 256 * KB);
    addBIOS(0x180000, 512 * KB);
    addBIOS(0x200000, 1 * MB);
    addBIOS(0x380000, 512 * KB);
    memcpy(before, flashMemory, flash.size);
    UserBanks_scan();
    // The smaller banks at the start of the bigger ones are listed too, as on a Xenium: there is no way to tell
    CHECK(strcmp(getBanksInMenu(), "256KB bank 2;256KB bank 3;512KB bank 2;256KB bank 5;512KB bank 3;1MB bank 2;256KB bank 11;512KB bank 6;") == 0);
    CHECK(modxoBank == 0x01 && isOnlyChange(0, 0));

    // Flashed and erased since then
    makeOSImage();
    CHECK(flashBank(MODXO_256KB_BANK(9), 256 * KB) == FlashErrorcodes_NoError);
    CHECK(contains(getBanksInMenu(), "256KB bank 9;") && UserBanks_isSaveFailed() == false && getBankListProblem() == NULL);
    switchOSBank(MODXO_512KB_BANK(2));
    Flash_startErasing(MODXO_512KB_BANK(2));
    CHECK(finishFlash() == FlashErrorcodes_NoError && contains(getBanksInMenu(), "512KB bank 2;") == false);
}

#define LIST_START      0xFF000
#define LIST_ENTRY_SIZE 68

static uint8_t* getEntry(int block) {
    return &flashMemory[LIST_START + 8 + block * LIST_ENTRY_SIZE];
}

static uint32_t getListChecksum(uint32_t size) {
    uint32_t state = 0xFFFFFFFF;

    for (int i = 4; i < size; i++) {
        state = crc32update(state, flashMemory[LIST_START + i]);
    }
    return ~state;
}

// As PrometheOS does. There are 16 entries, whatever the size of the flash is. slots has the ones that are used.
static void savePrometheOS(uint8_t minor, uint32_t size, const char* slots) {
    uint32_t checksum;

    memset(&flashMemory[LIST_START], 0xFF, MODXO_SECTOR_SIZE);
    memset(&flashMemory[LIST_START], 0x00, size);
    flashMemory[LIST_START + 4] = 1;
    flashMemory[LIST_START + 5] = minor;
    for (int i = 0; slots[i] != '\0'; i++) {
        getEntry(i)[1] = slots[i] - '0';
        if (slots[i] != '0') {
            sprintf((char*)&getEntry(i)[4], "BIOS %d", i);
        }
    }
    flashMemory[LIST_START + size - 1] = 0x33;
    checksum                           = getListChecksum(size);
    memcpy(&flashMemory[LIST_START], &checksum, sizeof(checksum));
}

// Valid, with these entries, and nothing else has changed
static bool isListValid(uint32_t size, const char* slots) {
    const uint32_t end = 8 + 16 * LIST_ENTRY_SIZE;
    uint32_t       checksum;

    memcpy(&checksum, &flashMemory[LIST_START], sizeof(checksum));
    for (int i = 0; i < 16; i++) {
        if (getEntry(i)[1] != (i < strlen(slots) ? slots[i] - '0' : 0)) {
            print("  Block %u has %u slots\n", i, getEntry(i)[1]);
            return false;
        }
    }
    return checksum == getListChecksum(size) && memcmp(&flashMemory[LIST_START + 4], &before[LIST_START + 4], 4) == 0 &&
           memcmp(&flashMemory[LIST_START + end], &before[LIST_START + end], MODXO_SECTOR_SIZE - end) == 0;
}

static bool isBankAndListChange(uint32_t start, uint32_t size) {
    return memcmp(flashMemory, before, LIST_START) == 0 &&
           memcmp(&flashMemory[1 * MB], &before[1 * MB], start - 1 * MB) == 0 &&
           memcmp(&flashMemory[start + size], &before[start + size], flash.size - start - size) == 0;
}

static void testPrometheOS(void) {
    static const uint32_t listSizes[] = {1273, 1275, 1553}; // Versions 1.4 to 1.6
    const char*           name;

    startTest("Modxo: the list of banks of PrometheOS");
    makeOSImage();
    for (int i = 0; i < sizeof(listSizes) / sizeof(listSizes[0]); i++) {
        const uint32_t size = listSizes[i];

        startModxo(0x01, 16 * MB, false);
        savePrometheOS(4 + i, size, "1020400010000001");
        memcpy(before, flashMemory, flash.size);
        UserBanks_scan();
        CHECK(strcmp(getBanksInMenu(), "256KB bank 1;512KB bank 2;1MB bank 2;256KB bank 9;256KB bank 16;") == 0);
        name = UserBanks_getName(MODXO_1MB_BANK(2));
        CHECK(name != NULL && strcmp(name, "BIOS 4") == 0 && modxoBank == 0x01 && isOnlyChange(0, 0));
    }

    // Each bank, flashed then erased
    startModxo(0x01, 16 * MB, false);
    for (int i = 0; i < getUserBankCount(); i++) {
        const UserBank* bank    = getUserBank(i);
        const int       block   = (bank->start - 1 * MB) / (256 * KB);
        FlashBank       toErase = bank->bank;
        char            slots[17];

        savePrometheOS(6, 1553, "1111111111111111");
        UserBanks_scan();
        UserBanks_setNextNameFromFile("Evox M8+ v1.6.bin");
        CHECK(flashBank(bank->bank, 256 * KB) == FlashErrorcodes_NoError && UserBanks_isSaveFailed() == false && getBankListProblem() == NULL);
        CHECK(modxoBank == 0x01 && isBankAndListChange(bank->start, bank->size));
        strcpy(slots, "1111111111111111");
        memset(&slots[block], '0', bank->size / (256 * KB));
        slots[block] = '0' + bank->size / (256 * KB);
        CHECK(isListValid(1553, slots) && strcmp((char*)&getEntry(block)[4], "Evox M8+ v1.6") == 0);
        UserBanks_scan(); // As once restarted
        name = UserBanks_getName(bank->bank);
        CHECK(UserBanks_hasBIOS(bank->bank) && name != NULL && strcmp(name, "Evox M8+ v1.6") == 0);

        memcpy(before, flashMemory, flash.size);
        eraseBank(&toErase);
        slots[block] = '0';
        CHECK(isListValid(1553, slots) && isBankAndListChange(bank->start, bank->size) && modxoBank == 0x01);
        UserBanks_scan();
        CHECK(UserBanks_hasBIOS(bank->bank) == false && UserBanks_getName(bank->bank) == NULL);
    }

    // The same BIOS again: the list stays as it is
    startModxo(0x01, 4 * MB, false);
    savePrometheOS(6, 1553, "10000000");
    UserBanks_scan();
    CHECK(flashBank(MODXO_256KB_BANK(3), 256 * KB) == FlashErrorcodes_NoError && isListValid(1553, "10100000"));
    flashEraseCount = 0;
    CHECK(flashBank(MODXO_256KB_BANK(3), 256 * KB) == FlashErrorcodes_NoError && flashEraseCount == 0 && isOnlyChange(0, 0));

    // XBlast OS in the main bank, and its settings, don't change the list
    CHECK(flashOS(FlashBank_OSBank) == FlashErrorcodes_NoError && isOnlyChange(MAIN_START, 256 * KB));

    // None, damaged, too old for this flash chip, or newer: nothing is written there
    for (int i = 0; i < 4; i++) {
        startModxo(0x01, 4 * MB, false);
        memset(&flashMemory[LIST_START], 0xFF, MODXO_SECTOR_SIZE);
        if (i != 0) {
            savePrometheOS(i == 2 ? 3 : i == 3 ? 7
                                               : 6,
                           1553, "10000000");
        }
        if (i == 1) {
            flashMemory[LIST_START + 700] ^= 1;
        }
        UserBanks_scan();
        CHECK(flashBank(MODXO_256KB_BANK(3), 256 * KB) == FlashErrorcodes_NoError);
        CHECK(isOnlyChange(0x180000, 256 * KB) && UserBanks_isSaveFailed() == (i == 1) && UserBanks_hasBIOS(MODXO_256KB_BANK(3)));
    }

    // The BIOS is fine, but not the list
    for (int i = 0; i < 4; i++) {
        startModxo(0x01, 4 * MB, false);
        savePrometheOS(6, 1553, "11000000");
        UserBanks_scan();
        flash.readTime  = 1;
        flash.staysBusy = i & 1;
        if (i < 2) {
            flash.stuckByte = LIST_START + 100;
        } else {
            flash.brokenByte = LIST_START + 8 + 5;
        }
        memcpy(before, flashMemory, flash.size);
        currentFlashBank = MODXO_256KB_BANK(2);
        clearScreen();
        __real_FlashFileFromBuffer(image, 256 * KB, true);
        CHECK(contains(screen, "Flashing successful") && contains(screen, "Unable to update the list of PrometheOS."));
        CHECK(contains(screen, (i & 1) ? "The chip stays busy." : i == 0 ? "Can't erase it."
                                                                         : "Byte 13 has changed: "));
        CHECK(isBankAndListChange(0x140000, 256 * KB) && modxoBank == 0x01);
    }
}

static bool loadCFG(void) {
    XBlastSettings settings;

    if (readSettingsFile(&settings) != 0) {
        return false;
    }
    importNewSettingsFromCFGLoad(&settings);
    return true;
}

static void testOSInMenu(void) {
    startTest("Modxo: XBlast OS is always in the main menu");
    makeOSImage();
    for (int isXBE = 0; isXBE < 2; isXBE++) {
        startModxo(isXBE ? 0x01 : 0x07, 4 * MB, isXBE); // 256KB bank 4
        memset(&flashMemory[1 * MB], 0xFF, 3 * MB);
        memcpy(&flashMemory[0x1C0000], image, 256 * KB);
        savePrometheOS(6, 1553, "10000000");
        UserBanks_scan();
        CHECK(strcmp(getBanksInMenu(), "256KB bank 4;") == 0);
        CHECK(strcmp(UserBanks_getName(MODXO_256KB_BANK(4)), "XBlast OS") == 0);
    }
    CHECK(isUserBank(MODXO_256KB_BANK(4)) && isUserBank(MODXO_1MB_BANK(2)) && isUserBank(MODXO_1MB_BANK(3)) == false);
    CHECK(isUserBank(FlashBank_ModxoMain) == false && isUserBank(FlashBank_Xenium256Bank1) == false);
}

static void testSettingsFile(void) {
    startTest("Modxo: xblast.cfg, also from another modchip");
    startModxo(0x01, 4 * MB, false);
    formatDisk();
    for (int i = 0; i < getUserBankCount(); i++) {
        xblastSettings.OSsettings.activeBank = getUserBank(i)->bank;
        CHECK(saveSettingsFile() == 0);
        xblastSettings.OSsettings.activeBank = BNKOS;
        CHECK(loadCFG() && xblastSettings.OSsettings.activeBank == getUserBank(i)->bank);
    }

    xblastSettings.OSsettings.activeBank = FlashBank_Xenium256Bank2;
    CHECK(saveSettingsFile() == 0 && loadCFG());
    CHECK(xblastSettings.OSsettings.activeBank == BNKOS);
}

void testModxo(void) {
    testDetection();
    testBankTable();
    testStartBank();
    testFlashBanks();
    testProtection();
    testBrokenFlash();
    testMainBank();
    testBoot();
    testModxoMenus();
    testBankContent();
    testPrometheOS();
    testOSInMenu();
    testSettingsFile();
}
