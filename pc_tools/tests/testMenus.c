// SPDX-License-Identifier: GPL-2.0-or-later

#include "BootEEPROM.h"
#include "BootFATX.h"
#include "BootIde.h"
#include "BootInterrupts.h"
#include "BootVideo.h"
#include "DeveloperMenuActions.h"
#include "EepromEditMenuActions.h"
#include "HDDFormatMenuActions.h"
#include "HDDInfoMenuActions.h"
#include "HDDLockMenuActions.h"
#include "HDDSpeedTest.h"
#include "MenuActions.h"
#include "MenuInits.h"
#include "ModchipMenuActions.h"
#include "ModchipRegisters.h"
#include "NetworkMenuActions.h"
#include "SMARTMenuActions.h"
#include "SystemMenuActions.h"
#include "ToolsMenuActions.h"
#include "VideoMenuActions.h"
#include "fakes.h"
#include "host.h"
#include "i2c.h"
#include "lib/misc/print.h"
#include "lib/misc/threads.h"
#include "misc/ConfirmDialog.h"
#include "misc/ScrollBar.h"
#include "string.h"
#include "tests.h"
#include "xblast/PowerManagement.h"
#include "xblast/settings/xblastSettings.h"
#include "xblast/settings/xblastSettingsDefs.h"

void HDDOperationsMenuDynamic(void* drive);
void HDDFormatMenuDynamic(void* drive);
void HDDLockUnlockMenuDynamic(void* drive);

// The original. The other tests only look at the entries.
void __real_TextMenu(TEXTMENU* menu, TEXTMENUITEM* selectedItem);
bool __real_ConfirmDialog(const char* question);
bool __real_ConfirmDialogOnce(const char* question);

// Entries that open another menu
static void (*const openers[])(void*) = {
    DrawChildTextMenu,
    BootSettingsMenuDynamic,
    TSOPMenuDynamic,
    BIOSNamesMenuDynamic,
    SystemMenuDynamic,
    EepromMenuDynamic,
    BankSelectDynamic,
    TSOPBankSelectMenuDynamic,
    XBlastScriptMenuDynamic,
    UncommittedChangesMenuDynamic,
    HDDOperationsMenuDynamic,
    HDDFormatMenuDynamic,
    HDDLockUnlockMenuDynamic,
    LargeHDDMenuDynamic,
    warningDisplayEepromEditMenu,
};

// Checks a menu and all the ones that can be opened from it
static void walkMenu(TEXTMENU* menu) {
    TEXTMENUITEM* previous = NULL;

    CHECK(menu->caption[0] != '\0');
    CHECK(menu->firstMenuItem != NULL);
    for (TEXTMENUITEM* item = menu->firstMenuItem; item != NULL; previous = item, item = item->nextMenuItem) {
        CHECK(item->previousMenuItem == previous);
        CHECK(item->caption[0] != '\0');
        CHECK((item->leftAction == NULL) == (item->rightAction == NULL));
        CHECK(item->leftAction == NULL || item->value[0] != '\0');
        CHECK(item->freesActionData == false || item->actionData != NULL);

        for (int i = 0; i < sizeof(openers) / sizeof(openers[0]); i++) {
            if (item->action == openers[i]) {
                item->action(item->actionData);
            }
        }
    }
}

static void showAllMenus(void) {
    clearScreen();
    onMenu = walkMenu;
    ResetDrawChildTextMenu(TextMenuInit());
    onMenu = NULL;
}

static void testAllMenus(void) {
    static const uint16_t modchips[] = {MODCHIP_ID_V1, MODCHIP_ID_V1_TSOP, MODCHIP_ID_XT, MODCHIP_ID_XT_TSOP, MODCHIP_ID_XX1, MODCHIP_ID_XXOPX, MODCHIP_ID_X3, MODCHIP_ID_XENIUM, MODCHIP_ID_MODXO, NO_MODCHIP};

    startTest("Menus: every menu, with different hardware");
    for (int i = 0; i < sizeof(modchips) / sizeof(modchips[0]); i++) {
        for (uint32_t options = 0; options < 32; options++) {
            resetXbox(modchips[i], options & 1);
            xbox.canSplitTSOP                     = options & 2;
            xblastSettings.OSsettings.TSOPcontrol = (options & 2) != 0;
            xblastSettings.flashScript.scriptSize = (options & 4) ? 5 : 0;
            if (options & 4) {
                memset(&xblastSettings.bakeeprom, 0xFF, sizeof(EEPROMDATA));
                setModchip(modchips[i], true);
            }

            for (int drive = 0; drive < 2; drive++) {
                DriveInfo* info         = &driveInfo[drive];
                info->exists            = drive == 0 || (options & 8);
                info->isAtapi           = drive == 1 && (options & 16);
                info->securityState     = options & 3;
                info->hasSMART          = (options & 4) != 0;
                info->isSMARTEnabled    = (options & 8) != 0;
                info->hasPartitionTable = (options & 16) != 0;
                info->sectorCount       = (options & 8) ? 4000000000ULL : SECTOR_EXTEND;
            }
            if (options == 16) {
                driveInfo[0].exists = false;
            }
            showAllMenus();
        }
    }
}

static void testHardwareEntries(void) {
    startTest("Menus: entries that depend on the hardware");
    resetXbox(MODCHIP_ID_V1, false);
    showAllMenus();
    CHECK(contains(menusShown, "<Boot settings>") && contains(menusShown, "<TSOP>") && contains(menusShown, "<BIOS names>") && contains(menusShown, "<Select XBlast Lite V1 flash bank>"));
    CHECK(contains(menusShown, "Save EEPROM to modchip;Restore EEPROM from modchip;"));
    CHECK(contains(menusShown, "<Flash menu : 256KB bank>HDD/USB;") && contains(menusShown, "Dump BIOS to HDD/USB;Erase bank;<Flash menu : OS bank>"));
    CHECK(contains(menusShown, "Exit XBlast") == false);
    CHECK(contains(menusShown, "<Scripts>Run script from HDD/USB;Save script to flash;<"));

    // Files can also come from a USB drive
    driveInfo[0].exists = false;
    showAllMenus();
    CHECK(contains(menusShown, "Run script from HDD/USB;Save script to flash;") && contains(menusShown, ">HDD/USB;"));
    CHECK(contains(menusShown, "Restore from file;") && contains(menusShown, "Dump EEPROM to HDD/USB;") && contains(menusShown, "Dump BIOS to HDD/USB;"));
    driveInfo[0].exists = true;

    memset(&xblastSettings.bakeeprom, 0xFF, sizeof(EEPROMDATA));
    showAllMenus();
    CHECK(contains(menusShown, "Save EEPROM to modchip;Edit EEPROM content;"));

    // The menu is opened again when there's a backup
    clearScreen();
    startSelect("Save EEPROM to modchip");
    EepromMenuDynamic(NULL);
    endSelect();
    breakOutOfMenu = 0;
    CHECK(contains(menusShown, "<EEPROM>Save EEPROM to modchip;Edit EEPROM content;"));
    CHECK(contains(menusShown, "<EEPROM>Save EEPROM to modchip;Restore EEPROM from modchip;"));
    CHECK(memcmp(&xblastSettings.bakeeprom, &eeprom, sizeof(EEPROMDATA)) == 0);

    // Settings of a modchip that isn't in use
    resetXbox(MODCHIP_ID_V1_TSOP, false);
    showAllMenus();
    CHECK(contains(menusShown, "Boot settings") == false && contains(menusShown, "<XBlast Mod settings>System settings;"));
    xblastSettings.OSsettings.TSOPcontrol = 1;
    showAllMenus();
    CHECK(contains(menusShown, "<Boot settings>TSOP recover force bank ;<System settings>"));

    // Nothing can be saved
    resetXbox(NO_MODCHIP, true);
    showAllMenus();
    CHECK(contains(menusShown, "Boot settings") == false && contains(menusShown, "Save EEPROM to modchip") == false && contains(menusShown, "Erase bank") == false);
    CHECK(contains(menusShown, "Exit XBlast") && contains(menusShown, "Save script to flash") == false);
}

static void testMenuPlaces(void) {
    startTest("Menus: where entries are");
    resetXbox(MODCHIP_ID_V1, false);
    SELECT("Diagnostics|EEPROM", ResetDrawChildTextMenu(TextMenuInit()));
    CHECK(contains(menusShown, ";File explorer;FTP server;Drives;Scripts;Diagnostics;") && contains(menusShown, "<EEPROM>Save EEPROM to modchip;"));
    SELECT("Drives", ResetDrawChildTextMenu(TextMenuInit()));
    CHECK(contains(menusShown, "Open tray;Close tray;"));

    driveInfo[0].securityState  = 1;
    driveInfo[0].hasSMART       = 1;
    driveInfo[0].isSMARTEnabled = 1;
    SELECT("Drives|Master", ResetDrawChildTextMenu(TextMenuInit()));
    CHECK(contains(menusShown, "<Master HDD>HDD info;Lock/Unlock menu;Read S.M.A.R.T. values;Disable S.M.A.R.T.;Partition info;Partition format menu;"));
}

static void testDriveEntries(void) {
    uint8_t drive = 1;

    startTest("Menus: entries that say what they do to a drive");
    resetXbox(MODCHIP_ID_V1, false);
    driveInfo[1].exists        = true;
    driveInfo[1].hasSMART      = true;
    driveInfo[1].securityState = DRIVE_SECURITY_SUPPORTED;
    HDDOperationsMenuDynamic(&drive);
    CHECK(contains(menusShown, "<Slave HDD>HDD info;Lock/Unlock menu;Read S.M.A.R.T. values;Enable S.M.A.R.T.;"));
    HDDLockUnlockMenuDynamic(&drive);
    CHECK(contains(menusShown, "<Lock/Unlock menu : Slave>Lock HDD;Lock HDD from network;Display HDD password;"));
    driveInfo[1].securityState |= DRIVE_SECURITY_ENABLED;
    HDDLockUnlockMenuDynamic(&drive);
    CHECK(contains(menusShown, "<Lock/Unlock menu : Slave>Unlock HDD;Unlock HDD from network;Display HDD password;"));
}

static uint32_t getPartitionInfoColor(const char* text) {
    uint8_t drive = 0;

    watchedColor  = 0;
    watchedText   = text;
    DisplayPartitionInfo(&drive);
    watchedText = NULL;
    return watchedColor;
}

// Where the free space is shown, or 0 if it isn't
static uint32_t findFreeSpace(const uint8_t drive, const uint32_t loops, const uint64_t size, uint32_t* left) {
    char text[40];

    sprintf(text, "Free: %uMB   Cluster", (uint32_t)(size >> 20));
    clearScreen();
    loopsBeforeButtons = loops;
    watchedTop         = 0;
    watchedLeft        = 0;
    watchedText        = text;
    DisplayPartitionInfo((void*)&drive);
    watchedText = NULL;
    *left       = watchedLeft;
    return watchedTop;
}

static void testPartitionFreeSpace(void) {
    static const char letters[] = "ECXYZFG"; // As in the table
    static uint8_t    data[3000000];
    FATXPartition*    partition;
    uint32_t          top, left, firstLeft;

    startTest("Menus: free space of the partitions");
    resetXbox(NO_MODCHIP, false);
    driveInfo[0].sectorCount = SECTOR_EXTEND + 40000000;
    driveInfo[0].isFATX      = true;
    formatDisk();
    FATXFormatCacheDrives(0, false);
    FATXFormatExtendedDrive(0, 5, SECTOR_EXTEND, 30000000);
    FATXFormatExtendedDrive(0, 6, SECTOR_EXTEND + 30000000, 5000000);
    driveInfo[0].hasPartitionTable = true;
    for (int i = 0; letters[i] != '\0'; i++) { // All different
        partition = FATXOpenDrive(0, letters[i]);
        CHECK(partition != NULL);
        for (int j = 0; j <= i; j++) {
            const char name[] = {'0' + j, '\0'};

            CHECK(FATXWriteFile(partition, FATX_ROOT_FAT_CLUSTER, name, data, sizeof(data)));
        }
        CloseFATXPartition(partition);
    }

    watchedText = "Active: Yes"; // The last one that's drawn before anything is counted
    DisplayPartitionInfo(&(uint8_t){0});
    firstLeft   = watchedLeft;
    watchedText = NULL;
    CHECK(firstLeft != vmode.xmargin + PAGE_MARGIN);
    for (int i = 0; letters[i] != '\0'; i++) {
        top = findFreeSpace(0, 1000, countFreeSpace(letters[i]), &left);
        // The line that was there
        CHECK(top == 45 + 52 + 16 * (5 + 2 * i) && left == firstLeft);
    }
    CHECK(contains(screen, "Free: ...") && contains(screen, "Free: ?") == false);

    // Closed before it's done
    CHECK(findFreeSpace(0, 2, countFreeSpace('G'), &left) == 0 && contains(screen, "Free: ..."));
    // Also in the middle of a transfer. The drive has to be done with the memory of the page after that.
    for (uint32_t loops = 1; loops < 40; loops++) {
        findFreeSpace(0, loops, 0, &left);
        CHECK(runningTransfers == 0);
    }

    // One that isn't formatted, and one that can't be read
    memset(data, 0, 4096);
    hostWriteDisk((uint64_t)SECTOR_CACHE1 * 512, data, 4096);
    xbox.badSector = SECTOR_CACHE2 + 8 + 100;
    CHECK(findFreeSpace(0, 1000, countFreeSpace('Z'), &left) != 0 && contains(screen, "Free: ?"));
    CHECK(findFreeSpace(0, 1000, countFreeSpace('Y'), &left) == 0);
    xbox.badSector = 0;
}

#define FORMAT_START_H 300000000
#define FORMAT_SIZE_H  1000000

static uint8_t  formatDrive, formatDriveH = 7 << 4;
static uint32_t formatLoops, resultLoops; // While it formats, and after that

static void     formatCDirectly(void) {
    FATXFormatDriveC(0, true);
}

static void formatEDirectly(void) {
    FATXFormatDriveE(0, true);
}

static void formatCacheDirectly(void) {
    FATXFormatCacheDrives(0, true);
}

static void formatHDirectly(void) {
    FATXFormatExistingDrive(0, 7);
}

static void formatSplitDirectly(void) {
    const uint64_t end  = FATXGetUsableEnd(0);
    const uint64_t half = (end - SECTOR_EXTEND) / 2 & ~7ULL;

    FATXFormatExtendedDrive(0, 5, SECTOR_EXTEND, half);
    FATXFormatExtendedDrive(0, 6, SECTOR_EXTEND + half, end - SECTOR_EXTEND - half);
}

static const struct {
    void (*direct)(void);
    void (*action)(void*);
    void* data;
    int   pages;
} formatActions[] = {
    {    formatCDirectly,        FormatDriveC,  &formatDrive, 1},
    {    formatEDirectly,        FormatDriveE,  &formatDrive, 1},
    {formatCacheDirectly,   FormatCacheDrives,  &formatDrive, 1},
    {    formatHDirectly, FormatExtendedDrive, &formatDriveH, 1},
    {formatSplitDirectly,    FormatEqualFAndG,  &formatDrive, 2},
};

static void prepareFormat(bool isFATX) {
    resetXbox(NO_MODCHIP, false);
    driveInfo[0].sectorCount = 976773168;
    FATXFormatExtendedDrive(0, 7, FORMAT_START_H, FORMAT_SIZE_H);
    driveInfo[0].isFATX = isFATX; // Or the BRFR area is written first
    xbox.writeCount     = 0;
    xbox.writesHash     = 0;
    clearScreen();
}

// The rest of XBlast OS goes on, but nothing may cut the power
static void checkFormatLoop(void) {
    CHECK(getCurrentThread() == NULL && canPowerDown() == (isFormatting() == false));
    if (isFormatting()) {
        formatLoops++;
    } else {
        CHECK(runningTransfers == 0);
        resultLoops++;
    }
}

static void testFormatThread(void) {
    startTest("Menus: formatting in a thread writes the same, in the same order");
    onLoop = checkFormatLoop;
    for (int i = 0; i < 2 * sizeof(formatActions) / sizeof(formatActions[0]); i++) {
        const int   action = i / 2;
        const bool  isFATX = i % 2;
        uint32_t    writeCount, writesHash;
        static char text[sizeof(screen)];

        prepareFormat(isFATX);
        formatActions[action].direct();
        writeCount = xbox.writeCount;
        writesHash = xbox.writesHash;
        strcpy(text, screen);
        CHECK(writeCount > 0 && contains(text, "[ ok ]") && contains(text, "[ !! ]") == false);

        prepareFormat(isFATX);
        formatLoops    = 0;
        resultLoops    = 0;
        buttonsIgnored = 0;
        formatActions[action].action(formatActions[action].data);
        CHECK(xbox.writeCount == writeCount && xbox.writesHash == writesHash);
        CHECK(formatLoops > writeCount && resultLoops >= formatActions[action].pages && isFormatting() == false);
        CHECK(buttonsIgnored == formatActions[action].pages); // Pressed while it was busy
        if (formatActions[action].pages == 1) {
            CHECK(contains(screen, text)); // After the question and the title
        }
    }

    // A drive that fails, at any write
    for (int writes = 0; writes < 12; writes++) {
        prepareFormat(true);
        xbox.writesLeft = writes;
        FormatDriveE(&formatDrive);
        CHECK(isFormatting() == false && canPowerDown());
        CHECK(contains(screen, "[ !! ]") == (xbox.writesLeft == 0 && xbox.writeCount > writes));
    }
    onLoop = NULL;
}

static void testPartitionMenus(void) {
    static const char standard[] = "<Partition format menu : Master>Format C drive;Format E drive;Format cache drives;Large HDD format;";
    static const char split[]    = "<Partition format menu : Master>Format C drive;Format E drive;Format F drive;Format G drive;Format cache drives;Large HDD format;";
    const uint8_t     zeros[512] = {0};
    uint8_t           drive      = 0;

    startTest("Menus: a format entry for each partition in the table");
    resetXbox(NO_MODCHIP, false);
    driveInfo[0].sectorCount = 976773168;
    driveInfo[0].isFATX      = true;
    CHECK(getPartitionInfoColor("Yes") == getTheme()->good);
    HDDFormatMenuDynamic(&drive);
    CHECK(contains(menusShown, standard));

    // The format menu gets the new entries when the other one is closed
    clearScreen();
    breakOutOfMenu = 0;
    SELECT("Large HDD format|F:, G: Split evenly", HDDFormatMenuDynamic(&drive));
    CHECK(strncmp(menusShown, standard, strlen(standard)) == 0 && contains(menusShown, split));
    CHECK(breakOutOfMenu == 1 && partitionsReplaced == false);
    clearScreen();
    SELECT("Format G drive", HDDFormatMenuDynamic(&drive));
    CHECK(contains(screen, "Confirm format G: drive?") && contains(screen, "[ !! ]") == false && contains(screen, "partition table") == false);

    driveInfo[0].isFATX = false; // The only "No": both partitions are active
    CHECK(getPartitionInfoColor("No") == getTheme()->bad && getPartitionInfoColor("Active: No") == 0);
    driveInfo[0].isFATX = true;

    // Without a table in sector 0. Afterwards the menu has F: and G: again.
    hostWriteDisk(0, zeros, sizeof(zeros));
    hostWriteDisk(976773167ULL * 512, zeros, sizeof(zeros));
    driveInfo[0].hasPartitionTable = false;
    clearScreen();
    breakOutOfMenu = 0;
    SELECT("Write partition table", HDDFormatMenuDynamic(&drive));
    CHECK(contains(menusShown, "Large HDD format;Write partition table;") && contains(menusShown, split) && breakOutOfMenu == 1);
    clearScreen();
    HDDFormatMenuDynamic(&drive);
    CHECK(contains(menusShown, split) && contains(menusShown, "Write partition table") == false);

    // No menu to close when it's opened at boot
    FormatOnlyF(&drive);
    DrawLargeHDDTextMenu(0);
    CHECK(partitionsReplaced && breakOutOfMenu == 0);
    partitionsReplaced = false;
    clearScreen();
    HDDFormatMenuDynamic(&drive);
    CHECK(contains(menusShown, "Format F drive;Format cache drives;"));

    CHECK(getPartitionInfoColor("Active: No") == getTheme()->text); // G:
    CHECK(getPartitionInfoColor("05: XBOX EXTRA F") == getTheme()->warning && getPartitionInfoColor("Active: Yes") == getTheme()->text);
    CHECK(getPartitionInfoColor("07:") == 0);
    FATXFormatExtendedDrive(0, 7, SECTOR_EXTEND + 1000000, 1000000);
    clearScreen();
    CHECK(getPartitionInfoColor("07: Drive H") == getTheme()->warning);
    for (const char* text = screen; *text != '\0'; text++) {
        CHECK(*text >= ' ' || *text == '\n' || *text == '\2');
    }
}

static void testMainMenu(void) {
    TEXTMENU* menu;
    int       count = 0;

    startTest("Menus: the main menu fits on the screen");
    resetXbox(MODCHIP_ID_V1, true); // Has every entry
    menu = TextMenuInit();
    for (TEXTMENUITEM* item = menu->firstMenuItem; item != NULL; item = item->nextMenuItem) {
        count++;
    }
    CHECK(count == 11);
    freeTextMenuAllocMem(menu);
}

static void testRefresh(void) {
    startTest("Menus: entries that change others");
    resetXbox(MODCHIP_ID_V1, false);
    xblastSettings.OSsettings.activeBank = BNKFULLTSOP;
    breakOutOfMenu                       = 0;
    SELECT("TSOP|Control Xbox TSOP ", BootSettingsMenuDynamic(NULL));
    CHECK(contains(menusShown, "<TSOP>Control Xbox TSOP ;Hide TSOP boot icon ;<TSOP>Control Xbox TSOP ;Hide TSOP boot icon ;TSOP recover force bank ;<Boot settings>"));
    CHECK(breakOutOfMenu == 1 && xblastSettings.OSsettings.activeBank == BNKTSOPSPLIT0);

    breakOutOfMenu = 0;
    SELECT("Reset system settings", SystemMenuDynamic(NULL));
    CHECK(breakOutOfMenu == 1 && strstr(&menusShown[1], "<System settings>") != NULL);

    // Nothing to load
    breakOutOfMenu = 0;
    SELECT("Load C:\\XBlast\\xblast.cfg", SystemMenuDynamic(NULL));
    CHECK(breakOutOfMenu == 0 && strstr(&menusShown[1], "<System settings>") == NULL);
}

static void testUncommittedChanges(void) {
    startTest("Menus: uncommitted changes");
    resetXbox(MODCHIP_ID_V1, false);
    UncommittedChangesMenuDynamic(NULL);
    CHECK(contains(menusShown, "No uncommitted change."));

    clearScreen();
    wipeEEPromUserSettings(NULL);
    xblastSettings.OSsettings.Quickboot ^= 1;
    xblastSettings.flashScript.scriptSize = 5;
    xblastSettings.bakeeprom.MACAddress[0] ^= 1;
    UncommittedChangesMenuDynamic(NULL);
    CHECK(contains(menusShown, "Boot script in flash modified;Backup EEPROM modified;SystemSettings=;"));
    CHECK(contains(menusShown, "No uncommitted change.") == false);
}

static void testBanks(void) {
    static const uint8_t order[2][5] = {
        { BNKOS, BNK512,        BNK256,   BNKFULLTSOP, BNKOS},
        {BNK512, BNK256, BNKTSOPSPLIT0, BNKTSOPSPLIT1, BNKOS}
    };
    char text[MENUCAPTIONSIZE + 1];

    startTest("Menus: banks");
    resetXbox(MODCHIP_ID_V1_TSOP, false);
    for (int split = 0; split < 2; split++) {
        xblastSettings.OSsettings.TSOPcontrol = split;
        xblastSettings.OSsettings.activeBank  = order[split][0];
        xblastSettings.OSsettings.altBank     = order[split][0];
        for (int i = 1; i < 5; i++) {
            incrementActiveBank(text);
            CHECK(xblastSettings.OSsettings.activeBank == order[split][i]);
            CHECK(strcmp(text, getBankName(order[split][i])) == 0);
            incrementAltBank(text);
            CHECK(xblastSettings.OSsettings.altBank == order[split][i]);
        }
        for (int i = 3; i >= 0; i--) {
            decrementActiveBank(text);
            CHECK(xblastSettings.OSsettings.activeBank == order[split][i]);
            decrementAltBank(text);
            CHECK(xblastSettings.OSsettings.altBank == order[split][i]);
        }
    }

    // Banks without a name use the text of the setting
    xblastSettings.OSsettings.biosName512Bank[0]        = '\0';
    xblastSettings.OSsettings.biosNameTSOPFullSplit0[0] = '\0';
    xblastSettings.OSsettings.TSOPcontrol               = 0;
    CHECK(strcmp(getLCDBankName(BNK512), getBankName(BNK512)) == 0);
    CHECK(strcmp(getLCDBankName(BNKTSOPSPLIT0), getBankName(BNKFULLTSOP)) == 0);
    CHECK(strcmp(getLCDBankName(BNKOS), "Menu") == 0);
    strcpy(xblastSettings.OSsettings.biosName512Bank, "12345678901234567890");
    CHECK(strcmp(getLCDBankName(BNK512), "12345678901234567890") == 0);
}

static void testToggles(void) {
    char text[MENUCAPTIONSIZE + 1];

    startTest("Menus: Yes/No settings");
    resetXbox(MODCHIP_ID_V1, false);
    eeprom.VideoFlags[2] = EEPROM_VidScreenLetterbox | EEPROM_VidResolutionEnable720p;
    toggle480p(text);
    CHECK(strcmp(text, "Yes") == 0);
    toggle720p(text);
    CHECK(strcmp(text, "No") == 0);
    toggle1080i(text);
    CHECK(strcmp(text, "Yes") == 0);
    CHECK(eeprom.VideoFlags[2] == (EEPROM_VidScreenLetterbox | EEPROM_VidResolutionEnable480p | EEPROM_VidResolutionEnable1080i));

    CHECK(xblastSettings.OSsettings.useUDMA == 1); // The default
    toggleUDMA(text);
    CHECK(strcmp(text, "No") == 0 && xblastSettings.OSsettings.useUDMA == 0);
    toggleUDMA(text);
    CHECK(strcmp(text, "Yes") == 0 && xblastSettings.OSsettings.useUDMA == 1);
    CHECK(xblastSettings.OSsettings.screenSaver == 1);
    toggleScreenSaver(text);
    CHECK(strcmp(text, "No") == 0 && xblastSettings.OSsettings.screenSaver == 0);
    toggleScreenSaver(text);
    CHECK(strcmp(text, "Yes") == 0 && xblastSettings.OSsettings.screenSaver == 1);
    CHECK(xblastSettings.OSsettings.checkIPConflict == 0);
    toggleIPConflictCheck(text);
    CHECK(strcmp(text, "Yes") == 0 && xblastSettings.OSsettings.checkIPConflict == 1);
    toggleIPConflictCheck(text);
    CHECK(strcmp(text, "No") == 0 && xblastSettings.OSsettings.checkIPConflict == 0);

    xblastSettings.OSsettings.Quickboot = 1;
    toggleQuickboot(text);
    CHECK(strcmp(text, "No") == 0 && xblastSettings.OSsettings.Quickboot == 0);
}

static void testFreeStacks(void) {
    uint8_t drive = 0;
    char    text[100];

    startTest("Developer tools: free stack of the threads");
    resetXbox(NO_MODCHIP, false);
    FormatDriveC(&drive);
    clearScreen();
    printFreeStacks(NULL);
    for (const Thread* thread = getFirstThread(); thread != NULL; thread = thread->next) {
        sprintf(text, "%s: %u of %u free", thread->name, getFreeStack(thread), THREAD_STACK_SIZE);
        CHECK(contains(screen, text) || thread->stackSize != THREAD_STACK_SIZE);
    }
    CHECK(contains(screen, "Format: "));
}

#ifdef DEV_FEATURES
static uint32_t menusOpened;

static void     revertFirstEntry(TEXTMENU* menu) {
    TEXTMENUITEM* item = menu->firstMenuItem;

    if (++menusOpened < 10 && item->action != NULL) {
        item->action(item->actionData);
    }
}

static void testRevert(void) {
    startTest("Menus: reverting all the changes one by one");
    resetXbox(MODCHIP_ID_V1, false);
    xblastSettings.OSsettings.staticIP[2] = 9;
    xblastSettings.flashScript.scriptSize = 5;
    xblastSettings.bakeeprom.MACAddress[0] ^= 1;
    setGameRegionValue(EEPROM_XBERegionJapan);
    eeprom.SerialNumber[0] ^= 1;
    updateFactoryChecksum(&eeprom);

    menusOpened = 0;
    onMenu      = revertFirstEntry;
    UncommittedChangesMenuDynamic(NULL);
    CHECK(menusOpened == 6); // 5 changes, and the empty menu
    CHECK(memcmp(&xblastSettings, &savedSettings, sizeof(xblastSettings)) == 0);
    CHECK(memcmp(&eeprom, &origEeprom, sizeof(eeprom)) == 0);
}
#endif

static uint32_t smbusReads;
static uint8_t  failingRegister; // 0 if they all work

int             i2cRead(const uint8_t address, const uint8_t deviceRegister, const uint8_t size, uint32_t* data) {
    CHECK(size == 1);
    smbusReads++;
    if (failingRegister != 0 && deviceRegister == failingRegister) {
        return ERR_I2C_ERROR_BUS;
    }
    *data = (address << 4 | deviceRegister) & 0xFF;
    return ERR_SUCCESS;
}

// What's on screen after this label, once these buttons are pressed
static bool isSMBusValue(const char* pressed, const char* label, const char* expected) {
    const char* value = NULL;

    clearScreen();
    buttons = pressed;
    SMBusRead(NULL);
    buttons = NULL;
    for (const char* text = screen; (text = strstr(text, label)) != NULL; text++) {
        value = text + strlen(label);
    }
    return value != NULL && strncmp(value, expected, strlen(expected)) == 0;
}

static bool isSMBusCount(const char* pressed, const char* expected) {
    return isSMBusValue(pressed, "Count: ", expected);
}

// How often the data or an error was drawn
static int countSMBusResults(const char* pressed) {
    int count = 0;

    clearScreen();
    buttons = pressed;
    SMBusRead(NULL);
    buttons = NULL;
    for (const char* text = screen; (text = strstr(text, "Data: ")) != NULL; text++) {
        count++;
    }
    return count;
}

static void testSMBusRead(void) {
    startTest("Developer tools: read registers from the SMBus");
    resetXbox(NO_MODCHIP, false);
    smbusReads      = 0;
    failingRegister = 0;

    // Address 1, 3 registers starting with 2
    CHECK(isSMBusValue("rdrrdrrA", "Data: \2", "12 13 14 ") && smbusReads == 3);
    CHECK(isSMBusValue("rdrrdrrS", "Data: \2", "12 13 14 ") && smbusReads == 6);
    failingRegister = 4;
    CHECK(isSMBusValue("rdrrdrrA", "Data: ", "i2c bus error!") && smbusReads == 9);
    failingRegister = 0;

    // Only shown for what was read, but selecting another line doesn't change that
    CHECK(isSMBusValue("", "Count: ", "0x01") && contains(screen, "Data") == false);
    CHECK(isSMBusValue("rdrrdrrAuud", "Register: 0x02\n\n\2Count: 0x03\n\n\2Press A or Enter to execute.\n\n\n\n\n\2Data: \2", "12 13 14 "));
    // Drawn again for each other line, until a value changes
    CHECK(countSMBusResults("rdrrdrrAr") == 1);
    CHECK(countSMBusResults("rdrrdrrAur") == 2);
    CHECK(countSMBusResults("rdrrdrrAuur") == 3);
    failingRegister = 4;
    CHECK(countSMBusResults("rdrrdrrAl") == 1);
    failingRegister = 0;
}

static uint32_t getSendColor(void (*page)(void*), const char* pressed) {
    clearScreen();
    watchedText = "Send";
    buttons     = pressed;
    page(NULL);
    buttons     = NULL;
    watchedText = NULL;
    return watchedColor;
}

static void testDeveloperPages(void) {
    startTest("Developer tools: up and down go around");
    CHECK(isSMBusCount("ur", "0x02") && isSMBusCount("dddur", "0x02"));
    CHECK(isSMBusValue("dddr", "Address: ", "0x01"));

    CHECK(getSendColor(LPCIOWrite, "") == getTheme()->text && getSendColor(LPCIOWrite, "u") == getTheme()->selected);
    CHECK(getSendColor(LPCIOWrite, "dd") == getTheme()->selected);
    CHECK(getSendColor(LPCIOWrite, "dddr") == getTheme()->text && contains(screen, "Address: 0x0100"));
    CHECK(getSendColor(LPCIORead, "") == getTheme()->text && getSendColor(LPCIORead, "u") == getTheme()->selected);
    CHECK(getSendColor(LPCIORead, "d") == getTheme()->selected && getSendColor(LPCIORead, "dd") == getTheme()->text);
}

static void testSMBusAddress(void) {
    startTest("Menus: addresses to read from the SMBus stay valid");
    resetXbox(NO_MODCHIP, false);

    // 7 bits
    CHECK(isSMBusValue("l", "Address: ", "0x7F"));
    CHECK(isSMBusValue("lr", "Address: ", "0x00"));
    CHECK(isSMBusValue("X", "Address: ", "0x70"));
    CHECK(isSMBusValue("rXY", "Address: ", "0x01"));
    // 8 bits
    CHECK(isSMBusValue("dl", "Register: ", "0xFF"));
    CHECK(isSMBusValue("dlr", "Register: ", "0x00"));
    CHECK(isSMBusValue("dX", "Register: ", "0xF0"));
    CHECK(isSMBusValue("dYYYYYYYY", "Register: ", "0x80"));
}

// A drive that only knows this password
static const char* rightPassword;
static int         attemptsLeft;

bool               CalculateDrivePassword(const int driveId, uint8_t* password, const EEPROMDATA* source) {
    memcpy(password, "12345678901234567890", DRIVE_PASSWORD_LENGTH);
    return EepromSanityCheck(source) != EEPROM_EncryptInvalid;
}

int BootIdeSetPassword(const int driveId, const uint8_t* password) {
    driveInfo[driveId].securityState |= DRIVE_SECURITY_ENABLED;
    return 0;
}

int BootIdeSendPassword(const int driveId, const ide_command_t command, const void* password, const bool isMaster) {
    CHECK(attemptsLeft > 0);
    if (rightPassword == NULL || strncmp(password, rightPassword, strlen(rightPassword)) != 0) {
        if (--attemptsLeft == 0) {
            driveInfo[driveId].securityState |= DRIVE_SECURITY_LOCKED_OUT;
        }
        return 1;
    }
    driveInfo[driveId].securityState &= ~DRIVE_SECURITY_LOCKED;
    if (command == IDE_CMD_SECURITY_DISABLE) {
        driveInfo[driveId].securityState &= ~DRIVE_SECURITY_ENABLED;
    }
    return 0;
}

// The vendor unlock has its own test in testIde.c. Here it's faked: off by default, so the master
// password flow is reached like before, and turned on to test the menu's success path.
static bool vendorCanUnlock;
static bool vendorUnlockWorks;

bool        BootIdeCanVendorUnlock(const int driveId) {
    return vendorCanUnlock;
}

bool BootIdeVendorUnlock(const int driveId) {
    if (vendorUnlockWorks == false) {
        return false;
    }
    driveInfo[driveId].securityState &= ~(DRIVE_SECURITY_LOCKED | DRIVE_SECURITY_ENABLED);
    return true;
}

static bool unlock(uint16_t state, const char* password, int attempts, const EEPROMDATA* source) {
    resetXbox(NO_MODCHIP, false);
    formatDisk();
    FATXSetInitMBR(0);
    driveInfo[0].securityState     = state;
    driveInfo[0].isFATX            = false;
    driveInfo[0].hasPartitionTable = false;
    rightPassword                  = password;
    attemptsLeft                   = attempts;
    clearScreen();
    return UnlockHDD(0, true, source);
}

static void testUnlock(void) {
    const uint16_t    password = DRIVE_SECURITY_SUPPORTED | DRIVE_SECURITY_ENABLED;
    const uint16_t    locked   = password | DRIVE_SECURITY_LOCKED;
    const EEPROMDATA* own      = &eeprom;
    EEPROMDATA        other;

    startTest("Menus: locking and unlocking a hard drive");
    CHECK(unlock(password, "1234", 1, own) && hasDrivePassword(0) == false);
    CHECK(contains(screen, "This drive is now unlocked.") && driveInfo[0].hasPartitionTable);
    CHECK(LockHDD(0, true, own) && hasDrivePassword(0) && contains(screen, "Make a note of the password above."));

    // With a master password, the partitions can be used too
    CHECK(unlock(locked, "XBOXSCENE", 5, own) && hasDrivePassword(0) == false);
    CHECK(contains(screen, "Unlock Using Master Password XBOXSCENE successful.") && driveInfo[0].hasPartitionTable);

    CHECK(unlock(locked, NULL, 5, own) == false && contains(screen, "No suitable password found."));
    CHECK(isDriveLocked(0) && driveInfo[0].hasPartitionTable == false);

    // A WD or Seagate drive: the password is read from the drive before the master passwords are tried
    vendorCanUnlock = vendorUnlockWorks = true;
    CHECK(unlock(locked, NULL, 5, own) && hasDrivePassword(0) == false);
    CHECK(contains(screen, "Read the password from the drive") && driveInfo[0].hasPartitionTable);
    vendorCanUnlock = vendorUnlockWorks = false;
    // It has to stop
    CHECK(unlock(locked, NULL, 2, own) == false && contains(screen, "Drive is locked out."));
    CHECK(UnlockHDD(0, true, own) == false && contains(screen, "Drive is now locked out."));

    // The EEPROM of another console, from the network. The master passwords aren't tried.
    memcpy(&other, &eeprom, sizeof(other));
    CHECK(unlock(locked, "1234", 1, &other) && driveInfo[0].hasPartitionTable);
    CHECK(unlock(locked, "TEAMASSEMBLY", 1, &other) == false && contains(screen, "Supplied EEPROM is not good!"));

    memset(&other, 0xFF, sizeof(other));
    CHECK(unlock(locked, "1234", 1, &other) == false && contains(screen, "eeprom corrupt?") && attemptsLeft == 1);
    CHECK(unlock(password, "1234", 1, &other) == false && LockHDD(0, false, &other) == false);
}

static void testStaticAddresses(void) {
    static const struct {
        void (*edit)(void*);
        uint8_t* setting;
    } addresses[] = {
        {     editStaticIP,      xblastSettings.OSsettings.staticIP},
        {   editStaticMask,    xblastSettings.OSsettings.staticMask},
        {editStaticGateway, xblastSettings.OSsettings.staticGateway},
        {   editStaticDNS1,    xblastSettings.OSsettings.staticDNS1},
        {   editStaticDNS2,    xblastSettings.OSsettings.staticDNS2},
    };

    startTest("Menus: editing the network addresses");
    for (int i = 0; i < sizeof(addresses) / sizeof(addresses[0]); i++) {
        XBlastSettings expected;
        char           text[50] = "old";

        resetXbox(MODCHIP_ID_V1, false);
        memcpy(&expected, &xblastSettings, sizeof(expected));
        typedText = "10.20.30";
        addresses[i].edit(text);
        CHECK(strcmp(text, "old") == 0 && memcmp(&expected, &xblastSettings, sizeof(expected)) == 0);

        typedText = "10.20.30.244";
        addresses[i].edit(text);
        memcpy((uint8_t*)&expected + (addresses[i].setting - (uint8_t*)&xblastSettings), "\x0A\x14\x1E\xF4", 4);
        CHECK(strcmp(text, "10.20.30.244") == 0 && memcmp(&expected, &xblastSettings, sizeof(expected)) == 0);
        typedText = NULL;
    }
}

static void testSMBusCount(void) {
    startTest("Menus: number of bytes to read from the SMBus stays between 1 and 16");
    resetXbox(NO_MODCHIP, false);

    CHECK(isSMBusCount("ddX", "0x01"));
    CHECK(isSMBusCount("ddrrrX", "0x01"));
    CHECK(isSMBusCount("ddrrrrX", "0x01"));
    CHECK(isSMBusCount("ddrrrrrX", "0x02"));
    CHECK(isSMBusCount("ddrrrrrrrrrrrrrrrr", "0x10"));
    CHECK(isSMBusCount("ddrrrrrrrrrrrrrrrrX", "0x0C"));
    CHECK(isSMBusCount("ddY", "0x05"));
    CHECK(isSMBusCount("ddYYX", "0x05"));
    CHECK(isSMBusCount("ddYYYY", "0x10"));
}

static char        actions[100]; // What the entries of the menu below did
static const char* closingAction;

static void        logAction(void* action) {
    strcpy(&actions[strlen(actions)], action);
    breakOutOfMenu = closingAction != NULL && strcmp(action, closingAction) == 0;
    clearScreen(); // Only leaves what is drawn after this
}

// Entries a to l. The second one also uses the other buttons, the third one does nothing.
static TEXTMENU* newButtonsMenu(void) {
    static char left[] = "l", right[] = "r", leftTrigger[] = "<", rightTrigger[] = ">"; // For logAction()
    TEXTMENU*   menu = newTextMenu("Buttons");
    char        caption[20];

    for (int i = 0; i < 12; i++) {
        sprintf(caption, "Entry %c.", 'a' + i);
        TEXTMENUITEM* item = addMenuItemWithValue(menu, caption, logAction, 'a' + i); // The value is also a string

        if (i == 1) {
            item->leftAction         = logAction;
            item->leftData           = left;
            item->rightAction        = logAction;
            item->rightData          = right;
            item->leftTriggerAction  = logAction;
            item->leftTriggerData    = leftTrigger;
            item->rightTriggerAction = logAction;
            item->rightTriggerData   = rightTrigger;
        } else if (i == 2) {
            item->action = NULL;
        }
    }
    return menu;
}

// Returns true if the menu does what's expected, and closes before the buttons that come after a space
static bool isMenuDoing(TEXTMENU* menu, const char* pressed, const char* expected) {
    char        used[50];
    const char* rest = strchr(pressed, ' ');

    strcpy(used, pressed);
    if (rest != NULL) {
        strcpy(&used[rest - pressed], rest + 1);
    }
    actions[0]     = '\0';
    breakOutOfMenu = 0;
    buttons        = used;
    __real_TextMenu(menu, menu->firstMenuItem);

    const bool isRestLeft = strcmp(buttons, rest != NULL ? rest + 1 : "") == 0;

    buttons               = NULL;
    return isRestLeft && breakOutOfMenu == 0 && strcmp(actions, expected) == 0;
}

static void testMenuButtons(void) {
    resetXbox(NO_MODCHIP, false);
    startTest("Menus: what each button does");
    TEXTMENU* menu = newButtonsMenu();

    CHECK(isMenuDoing(menu, "A", "a"));
    CHECK(isMenuDoing(menu, "SdSuA", "aba"));
    CHECK(isMenuDoing(menu, "uAuAdAdA", "lkla")); // Around, in both directions
    CHECK(isMenuDoing(menu, "dddddddddddAdAdA", "lab"));
    areButtonsHeld = true; // Stops at the ends
    CHECK(isMenuDoing(menu, "uuA", "a"));
    CHECK(isMenuDoing(menu, "ddddddddddddddA", "l"));
    areButtonsHeld = false;
    CHECK(isMenuDoing(menu, "dl<r>A", "l<r>b"));
    CHECK(isMenuDoing(menu, "eAhAeuAhdA", "lakb")); // End and Home
    CHECK(isMenuDoing(menu, "hAeeAdA", "ala"));
    CHECK(isMenuDoing(menu, "lr<>A", "a"));    // These do nothing here
    CHECK(isMenuDoing(menu, "ddASlrdA", "d")); // Same with A
    CHECK(isMenuDoing(menu, "dAB A", "b"));
    CHECK(isMenuDoing(menu, "B A", ""));

    // An action that closes the menu
    static const char* const closing[] = {"l", "r", "<", ">"};
    for (int i = 0; i < 4; i++) {
        char pressed[10];

        sprintf(pressed, "d%s A", closing[i]);
        closingAction = closing[i];
        CHECK(isMenuDoing(menu, pressed, closing[i]));
    }
    closingAction = "a";
    CHECK(isMenuDoing(menu, "A A", "a"));
    closingAction = NULL;
    freeTextMenuAllocMem(menu);

    TEXTMENU* empty = newTextMenu("Empty");
    breakOutOfMenu  = 1;
    __real_TextMenu(empty, NULL);
    CHECK(breakOutOfMenu == 0);
    freeTextMenuAllocMem(empty);
}

static void testMenuScrolling(void) {
    startTest("Menus: scrolling");
    TEXTMENU* menu = newButtonsMenu();

    CHECK(isMenuDoing(menu, "dddddddddA", "j")); // The last one that fits
    CHECK(contains(screen, "Entry a.") && contains(screen, "Entry j.") && contains(screen, "Entry k.") == false);
    CHECK(isMenuDoing(menu, "ddddddddddA", "k"));
    CHECK(contains(screen, "Entry a.") == false && contains(screen, "Entry b.") && contains(screen, "Entry k.") && contains(screen, "Entry l.") == false);
    CHECK(isMenuDoing(menu, "dddddddddddA", "l"));
    CHECK(contains(screen, "Entry b.") == false && contains(screen, "Entry c.") && contains(screen, "Entry l."));
    CHECK(isMenuDoing(menu, "ddddddddddduuuuuuuuuuA", "b"));
    CHECK(contains(screen, "Entry a.") == false && contains(screen, "Entry b.") && contains(screen, "Entry k."));

    CHECK(isMenuDoing(menu, "eA", "l"));
    CHECK(contains(screen, "Entry b.") == false && contains(screen, "Entry c.") && contains(screen, "Entry l."));
    CHECK(isMenuDoing(menu, "ehA", "a"));
    CHECK(contains(screen, "Entry a.") && contains(screen, "Entry j.") && contains(screen, "Entry k.") == false);

    CHECK(isMenuDoing(menu, "uA", "l"));
    CHECK(contains(screen, "Entry b.") == false && contains(screen, "Entry c.") && contains(screen, "Entry l."));
    CHECK(isMenuDoing(menu, "udA", "a"));
    CHECK(contains(screen, "Entry a.") && contains(screen, "Entry j.") && contains(screen, "Entry k.") == false);

    menu->visibleCount = 3;
    CHECK(isMenuDoing(menu, "dddA", "d"));
    CHECK(contains(screen, "Entry a.") == false && contains(screen, "Entry b.") && contains(screen, "Entry d.") && contains(screen, "Entry e.") == false);
    freeTextMenuAllocMem(menu);
}

static bool isThumb(uint32_t top, uint32_t bottom) {
    return scrollThumb.top == top && scrollThumb.top + scrollThumb.height == bottom;
}

static void testScrollBar(void) {
    startTest("Menus: scroll bar");
    scrollBarsDrawn = 0;
    drawScrollBar(100, 50, 320, 0, 10, 0);
    drawScrollBar(100, 50, 320, 0, 10, 10);
    CHECK(scrollBarsDrawn == 0); // Everything fits
    drawScrollBar(100, 50, 320, 0, 10, 20);
    CHECK(scrollBarsDrawn == 1 && isThumb(50, 210));
    drawScrollBar(100, 50, 320, 5, 10, 20);
    CHECK(isThumb(130, 290));
    drawScrollBar(100, 50, 320, 10, 10, 20);
    CHECK(isThumb(210, 370));

    // Still visible in a huge folder
    drawScrollBar(100, 50, 320, 0, 10, 4096);
    CHECK(scrollThumb.top == 50 && scrollThumb.height >= 8);
    drawScrollBar(100, 50, 320, 4086, 10, 4096);
    CHECK(scrollThumb.top + scrollThumb.height == 370 && scrollThumb.height >= 8);

    // 10 of the 12 entries fit, on 320 lines
    TEXTMENU* menu = newButtonsMenu();
    CHECK(isMenuDoing(menu, "dddddddddA", "j") && isThumb(97, 363));
    CHECK(isMenuDoing(menu, "ddddddddddA", "k") && isThumb(124, 390));
    CHECK(isMenuDoing(menu, "dddddddddddA", "l") && isThumb(151, 417));
    CHECK(isMenuDoing(menu, "ddddddddddduuuuuuuuuuuA", "a") && isThumb(97, 363));
    menu->visibleCount = 12;
    scrollBarsDrawn    = 0;
    CHECK(isMenuDoing(menu, "dddddddddddA", "l") && scrollBarsDrawn == 0);
    freeTextMenuAllocMem(menu);

    CHECK(getFittingItemCount() == 10);
    vmode.width  = 1280;
    vmode.height = 720;
    CHECK(getFittingItemCount() == 17);
    vmode.width  = 640;
    vmode.height = 480;
}

static void addLetters(void* parameter) {
    char* text = parameter;

    strcpy(&text[strlen(text)], "abcd");
}

// Where the line with this text is
static uint32_t getLeft(TEXTMENU* menu, const char* pressed, const char* text) {
    watchedText = text;
    watchedLeft = 0;
    buttons     = pressed;
    __real_TextMenu(menu, NULL);
    buttons     = NULL;
    watchedText = NULL;
    return watchedLeft;
}

// Characters are 8 pixels wide here, also the one that makes them big
static void testCentering(void) {
    TEXTMENU*     menu = newTextMenu("Menu");
    TEXTMENUITEM* item;

    startTest("Menus: in the center");
    addMenuItem(menu, "short", NULL, NULL);
    item = addMenuSetting(menu, "0123456789", "", NULL, addLetters, NULL);
    CHECK(getLeft(menu, "", "short") == (640 - 6 * 8) / 2);
    CHECK(getLeft(menu, "", "0123") == (640 - 11 * 8) / 2);
    CHECK(getLeft(menu, "dll", "0123") == (640 - 19 * 8) / 2);

    memset(item->caption, 'x', MENUCAPTIONSIZE);
    item->value[0] = '\0';
    CHECK(getLeft(menu, "", "xxx") == 50);

    // Not under the scroll bar
    memset(item->caption, 0, sizeof(item->caption));
    memset(item->caption, 'x', 63);
    CHECK(getLeft(menu, "", "xxx") == (640 - 64 * 8) / 2);
    menu->visibleCount = 1;
    CHECK(getLeft(menu, "d", "xxx") == 640 - 50 - 16 - 64 * 8);
    CHECK(getLeft(menu, "", "short") == (640 - 6 * 8) / 2);
    menu->hasBorder = true;
    CHECK(getLeft(menu, "", "short") == 50);
    freeTextMenuAllocMem(menu);
}

static void testCenteredText(void) {
    startTest("Pages: text in the center");
    watchedText = "abcd";
    CHECK(centerScreenPrintk(100, "\nab\n\nabcd\n") == 100 + 4 * 16);
    CHECK(watchedLeft == (640 - 5 * 8) / 2 && watchedTop == 100 + 3 * 16); // Line breaks are 8 pixels wide here too
    CHECK(centerPrintK(200, 50, "%d\n%scd", 1234, "ab") == 50 + 16 && watchedLeft == 200 - 4 * 8 / 2 && watchedTop == 50 + 16);
    centerScreenPrintk(100, "%s", "%d"); // Only the first text is a format
    CHECK(centerScreenPrintk(100, "%s", "") == 100);

    printCenteredBlock("\nab\n\nabcdefgh\n");
    CHECK(watchedLeft == (640 - 8 * 8) / 2);

    // The footer is at the bottom, or under what's there
    watchedText = "to return";
    buttons     = "";
    textY       = 100;
    UIFooter();
    CHECK(watchedTop == 480 - 44);
    textY = 430;
    UIFooter();
    CHECK(watchedTop == 446);
    buttons     = NULL;
    watchedText = NULL;
}

static uint32_t getRowTop(TEXTMENU* menu, const char* text) {
    getLeft(menu, "", text);
    return watchedTop;
}

static void testTable(void) {
    static const TEXTMENUCOLUMN columns[] = {
        {  0, false},
        {100,  true}
    };
    TEXTMENU* menu = newTextMenu("Table");
    char      text[10];

    startTest("Menus: a table with as many rows as fit");
    menu->smallChars   = true;
    menu->columns      = columns;
    menu->columnCount  = 2;
    menu->tableWidth   = 100;
    menu->columnTitles = "Name\tValue";
    menu->status       = "All fine";
    menu->statusColor  = getTheme()->good;
    for (int i = 1; i <= 30; i++) {
        sprintf(text, "row%02d\t%d", i, i);
        addMenuItem(menu, text, NULL, NULL);
        if (i == 5 || i == 15) {
            useTableHeight(menu);
            CHECK(getRowTop(menu, "row01") == 129);
            CHECK(getRowTop(menu, i == 5 ? "row05" : "row15") == 129 + (i - 1) * 16);
        }
    }
    useTableHeight(menu);
    CHECK(getRowTop(menu, "All fine") == 85 && watchedColor == getTheme()->good);
    CHECK(getRowTop(menu, "Status: ") == 85 && watchedColor == getTheme()->text && watchedLeft == (640 - 16 * 8) / 2);
    CHECK(menu->visibleCount == 19 && getRowTop(menu, "row19") == 129 + 18 * 16);
    vmode.height = 720;
    useTableHeight(menu);
    CHECK(menu->visibleCount >= 30 && getRowTop(menu, "row30") == 129 + 29 * 16);
    vmode.height = 480;
    freeTextMenuAllocMem(menu);
}

static void testValueColumn(void) {
    TEXTMENU* menu = newTextMenu("Menu");

    startTest("Menus: values in a column");
    menu->hasValueColumn = true;
    addMenuItem(menu, "Without a value", NULL, NULL);
    addMenuSetting(menu, "Long name ", "No", NULL, addLetters, NULL);
    addMenuSetting(menu, "Name ", "Letters", NULL, NULL, NULL);
    clearScreen();
    // Both lines are 16 characters. There's another space before the value.
    CHECK(getLeft(menu, "", "Name") == (640 - 16 * 8) / 2);
    CHECK(contains(screen, "Without a value\n") && contains(screen, "Long name \2[No]\n") && contains(screen, "Name \2[Letters]\n"));
    CHECK(getRowTop(menu, "Name") == 97 + 2 * 32);
    // The values end at the same place
    CHECK(getLeft(menu, "", "[Letters]") == (640 + 16 * 8) / 2 - 10 * 8);
    CHECK(getLeft(menu, "", "[No]") == (640 + 16 * 8) / 2 - 5 * 8);

    // The names don't move while a value changes, unless it doesn't fit anymore
    CHECK(getLeft(menu, "dll", "Name") == (640 - 16 * 8) / 2 && contains(screen, "[Noabcdabcd]"));
    CHECK(getLeft(menu, "", "Name") == (640 - 24 * 8) / 2);
    CHECK(getLeft(menu, "", "[Letters]") == (640 + 24 * 8) / 2 - 10 * 8);
    CHECK(getLeft(menu, "dlllllllll", "Name") < (640 - 24 * 8) / 2);

    // A value that's too long doesn't take the others with it
    CHECK(getLeft(menu, "dlll", "[Letters]") + 10 * 8 <= 640 - 50);
    freeTextMenuAllocMem(menu);
}

// Back is pressed after the buttons
static bool isConfirmed(bool (*dialog)(const char*), const char* question, const char* pressed) {
    bool result;

    clearScreen();
    buttons = pressed;
    result  = dialog(question);
    buttons = NULL;
    return result;
}

static void testConfirmDialog(void) {
    char longQuestion[250];

    startTest("Confirm dialog: only Start confirms");
    lastConfirmedQuestion[0] = '\0';
    CHECK(isConfirmed(__real_ConfirmDialog, "Format?", "S") && contains(screen, "Format?"));
    CHECK(isConfirmed(__real_ConfirmDialog, "Format?", "") == false && contains(screen, "Format?")); // Always asked again

    CHECK(isConfirmed(__real_ConfirmDialogOnce, "Region?", "") == false);
    CHECK(isConfirmed(__real_ConfirmDialogOnce, "Region?", "") == false && contains(screen, "Region?")); // It was refused
    CHECK(isConfirmed(__real_ConfirmDialogOnce, "Region?", "S") && contains(screen, "Region?"));
    CHECK(isConfirmed(__real_ConfirmDialogOnce, "Region?", "") && screen[0] == '\0'); // Not asked again
    CHECK(isConfirmed(__real_ConfirmDialogOnce, "Other?", "") == false);
    CHECK(isConfirmed(__real_ConfirmDialog, "Region?", "") == false && contains(screen, "Region?"));

    // Until the menu is closed
    TEXTMENU* menu = newTextMenu("Menu");
    addMenuItem(menu, "Entry", NULL, NULL);
    buttons = "";
    __real_TextMenu(menu, NULL);
    freeTextMenuAllocMem(menu);
    CHECK(isConfirmed(__real_ConfirmDialogOnce, "Region?", "") == false && contains(screen, "Region?"));

    memset(longQuestion, 'x', sizeof(longQuestion) - 1);
    longQuestion[sizeof(longQuestion) - 1] = '\0';
    CHECK(isConfirmed(__real_ConfirmDialogOnce, longQuestion, "S"));
    CHECK(isConfirmed(__real_ConfirmDialogOnce, longQuestion, "") && screen[0] == '\0');
    lastConfirmedQuestion[0] = '\0';
}

static bool lockDriveC(void) {
    return LockHDD(0, true, &eeprom);
}

static bool unlockDriveC(void) {
    return UnlockHDD(0, true, &eeprom);
}

#ifdef DEV_FEATURES
static void runEveryEntry(TEXTMENU* menu) {
    menusOpened++;
    for (TEXTMENUITEM* item = menu->firstMenuItem; item != NULL; item = item->nextMenuItem) {
        if (item->action != NULL) {
            item->action(item->actionData);
        }
    }
}
#endif

static void testCancel(void) {
    static uint8_t drive  = 0;
    static uint8_t driveH = 7 << 4;
    static char    text[50];
    static const struct {
        void (*function)(void*);
        void*       data;
        const char* question; // All that is on the screen
    } entries[] = {
        {           FormatCacheDrives,  &drive,           "Confirm format cache drives?"},
        {                FormatDriveC,  &drive,               "Confirm format C: drive?"},
        {                FormatDriveE,  &drive,               "Confirm format E: drive?"},
        {                 FormatOnlyF,  &drive, "Confirm format:\n\2F: take all, no G:?"},
        {         FormatExtendedDrive, &driveH,               "Confirm format H: drive?"},
        {               resetSettings,    NULL,      "Confirm reset XBlast OS settings?"},
        {         incrementGameRegion,    text,            "Confirm change Game region?"},
        {         decrementGameRegion,    text,            "Confirm change Game region?"},
        {           saveEEPromToFlash,    NULL,      "Overwrite back up EEProm content?"},
        {warningDisplayEepromEditMenu,    NULL,      "Use these tools at your own risk!"},
        {      wipeEEPromUserSettings,    NULL,      "Reset user EEProm settings(safe)?"},
        {               loadXBlastcfg,    NULL,  "Restore settings from \"xblast.cfg\"?"},
        {          LastResortRecovery,    NULL,   "Overwrite EEPROM with generic image?"},
#ifdef DEV_FEATURES
        {               saveXBlastcfg,    NULL,          "Write C:\\XBlast\\xblast.cfg?"},
#endif
    };
    XBlastSettings settings;
    EEPROMDATA     oldEeprom, edited;

    startTest("Menus: nothing happens when a question is cancelled");
    resetXbox(MODCHIP_ID_V1, false);
    formatDisk();
    xblastSettings.OSsettings.fanSpeed = 55;
    eeprom.MACAddress[0] ^= 1;
    memcpy(&settings, &xblastSettings, sizeof(settings));
    memcpy(&oldEeprom, &eeprom, sizeof(oldEeprom));
    memset(&edited, 0x55, sizeof(edited));
    editeeprom      = &edited;
    xbox.writesLeft = 1000000;
    isDialogRefused = true;

    for (int i = 0; i < sizeof(entries) / sizeof(entries[0]); i++) {
        strcpy(text, "old");
        clearScreen();
        entries[i].function(entries[i].data);
        CHECK(strcmp(screen, entries[i].question) == 0 && menusShown[0] == '\0');
        CHECK(xbox.writesLeft == 1000000 && strcmp(text, "old") == 0);
        CHECK(memcmp(&settings, &xblastSettings, sizeof(settings)) == 0);
        CHECK(memcmp(&oldEeprom, &eeprom, sizeof(eeprom)) == 0);
        CHECK(editeeprom == &edited && edited.Checksum2[0] == 0x55);
    }

    clearScreen();
    CHECK(lockDriveC() == false && strcmp(screen, "Confirm Lock HDD?") == 0);
    clearScreen();
    CHECK(unlockDriveC() == false && strcmp(screen, "Confirm Unlock HDD?") == 0);

    // The image is for another revision
    xbox.revision = XboxMotherboardRevision_1_6;
    CHECK(loadEEPROMImage((uint8_t*)&eeprom, sizeof(eeprom), true) == false);
    CHECK(contains(screen, "EEPROM versions mismatch!") && contains(screen, "Aborted operation.") && edited.Checksum2[0] == 0x55);
    isDialogRefused = false;
    CHECK(loadEEPROMImage((uint8_t*)&eeprom, sizeof(eeprom), true) && edited.Checksum2[0] != 0x55);
    editeeprom = NULL;

#ifdef DEV_FEATURES
    xblastSettings.flashScript.scriptSize = 5;
    xblastSettings.bakeeprom.MACAddress[0] ^= 1;
    memcpy(&settings, &xblastSettings, sizeof(settings));
    isDialogRefused = true;
    menusOpened     = 0;
    onMenu          = runEveryEntry;
    clearScreen();
    UncommittedChangesMenuDynamic(NULL);
    onMenu          = NULL;
    isDialogRefused = false;
    CHECK(contains(screen, "Boot script in flash modified") && contains(screen, "Backup EEPROM modified") && menusOpened == 1);
    CHECK(memcmp(&settings, &xblastSettings, sizeof(settings)) == 0 && memcmp(&oldEeprom, &eeprom, sizeof(eeprom)) == 0);
#endif
}

static void testSpeed(void) {
    static const uint64_t sizes[] = {SECTOR_EXTEND, 0x30000000};
    uint8_t               drive   = 0;

    startTest("Menus: speed test of a hard drive");
    for (int i = 0; i < 2; i++) {
        resetXbox(MODCHIP_ID_V1, false);
        driveInfo[0].udmaModes   = 0x3F;
        driveInfo[0].hasLBA      = true;
        driveInfo[0].sectorCount = sizes[i];
        xbox.writesLeft          = 1000000;
        TestHDDSpeed(&drive);
        CHECK(contains(screen, "with PIO") == false && contains(screen, "\nReading with UDMA2 : 32.7 MB/s") && contains(screen, "\nThe data was right up to UDMA5.") && contains(screen, "uses UDMA2 for this drive."));
        CHECK(contains(screen, "failed") == false && xbox.writesLeft == 1000000 && xbox.writeCount == 0);
    }

    // Where the commands with 48 bits start
    xbox.wrongUDMASector = 0x10000000;
    clearScreen();
    TestHDDSpeed(&drive);
    CHECK(contains(screen, "UDMA2 read wrong data at sector 268435355") && contains(screen, "The read test failed.") && contains(screen, "uses PIO for this drive."));
    driveInfo[0].udmaFailures = 0;

    xbox.wrongUDMASector      = 0;
    xbox.badUDMASector        = 0x30000000 - 1;
    clearScreen();
    TestHDDSpeed(&drive);
    CHECK(contains(screen, "The read test failed.") && contains(screen, "MB/s") == false);

    xbox.badUDMASector = 0;
    xbox.badSector     = 5;
    clearScreen();
    TestHDDSpeed(&drive);
    CHECK(contains(screen, "Unable to read sector 5 with PIO") && contains(screen, "The read test failed."));

    xbox.udmaReads         = 0;
    driveInfo[0].udmaModes = 0x03;
    clearScreen();
    TestHDDSpeed(&drive);
    CHECK(contains(screen, "This drive can't do UDMA2 or faster.") && xbox.udmaReads == 0);

    // It can't be read without the password
    HDDOperationsMenuDynamic(&drive);
    CHECK(contains(menusShown, "Partition format menu;Speed test;"));
    driveInfo[0].securityState = 0x0007;
    clearScreen();
    HDDOperationsMenuDynamic(&drive);
    CHECK(contains(menusShown, "Speed test;") == false);
}

static void testFastModes(void) {
    static const struct {
        uint8_t modes, conductors, badReadMode, badWriteMode;
        bool    hasWrites;
        int     fastestRead, fastestWrite;
    } drives[] = {
        {0x3F, 80, 0, 0,  true, 5, 5},
        {0x3F, 80, 0, 0, false, 5, 0},
        {0x3F,  0, 4, 0,  true, 3, 3},
        {0x3F, 40, 0, 0,  true, 5, 5}, // It isn't certain, so they are tested too
        {0x3F, 80, 0, 5,  true, 5, 4},
        {0x3F, 80, 3, 0,  true, 2, 2},
        {0x1F, 80, 0, 0,  true, 4, 4},
        {0x07, 80, 0, 0,  true, 2, 2},
    };
    static const char* const speeds[] = {"32.7", "43.6", "65.5", "131.0"};
    uint8_t                  drive    = 0;
    char                     text[100];

    startTest("Menus: speed test of UDMA3 to 5");
    for (int i = 0; i < sizeof(drives) / sizeof(drives[0]); i++) {
        resetXbox(MODCHIP_ID_V1, false);
        driveInfo[0].udmaModes       = drives[i].modes;
        driveInfo[0].hasLBA          = true;
        driveInfo[0].isFATX          = drives[i].hasWrites;
        driveInfo[0].cableConductors = drives[i].conductors;
        xbox.badReadMode             = drives[i].badReadMode;
        xbox.badWriteMode            = drives[i].badWriteMode;
        clearScreen();
        TestHDDSpeed(&drive);
        for (int mode = 2; mode <= 5; mode++) {
            sprintf(text, "\nReading with UDMA%d : %s MB/s", mode, speeds[mode - 2]);
            CHECK(contains(screen, text) == (mode <= drives[i].fastestRead));
            sprintf(text, "\nWriting with UDMA%d : ", mode);
            CHECK(contains(screen, text) == (mode <= drives[i].fastestWrite));
            sprintf(text, "\nUDMA%d doesn't work.", mode);
            CHECK(contains(screen, text) == (mode == drives[i].badReadMode || mode == drives[i].badWriteMode));
        }
        CHECK(contains(screen, "Does the cable have 80 wires?") == (drives[i].badReadMode != 0 && drives[i].conductors != 80));
        CHECK(contains(screen, "This drive can't do more than UDMA2.") == (drives[i].modes == 0x07));
        CHECK(contains(screen, "This drive can't do more than UDMA4.") == (drives[i].modes == 0x1F) && contains(screen, "with PIO") == false);
        sprintf(text, "\nThe data was right up to UDMA%d.", drives[i].fastestRead);
        CHECK(contains(screen, text));
        sprintf(text, "\nThe data was right up to UDMA%d. The old data on Z: is back.", drives[i].fastestWrite);
        CHECK(contains(screen, text) == drives[i].hasWrites);
        CHECK(contains(screen, "test failed") == false);
        CHECK((xbox.udmaMode == 0 || xbox.udmaMode == 2) && driveInfo[0].udmaFailures == 0); // Like before
        CHECK(contains(screen, "uses UDMA2 for this drive."));
    }
}

static uint8_t cacheBefore[SECTORS_CACHE3 / 128 * 512], cacheAfter[sizeof(cacheBefore)];

// Around the middle of Z:, more than what the test uses
static void    readCache(uint8_t* data) {
    CHECK(hostReadDisk((SECTOR_CACHE3 + SECTORS_CACHE3 / 2 - 2048) * 512ULL, data, sizeof(cacheBefore)));
}

static uint32_t speedTestLoops, writingLoops;
static bool     isTurnedOff;

// Real consoles turn off at the first one with canPowerDown()
static void     checkSpeedTestLoop(void) {
    if (isTurnedOff) {
        return;
    }
    speedTestLoops++;
    writingLoops += isTestingWrites();
    CHECK(canPowerDown() == (isTestingWrites() == false));
    if (isPowerButtonPressed && canPowerDown()) {
        isTurnedOff = true;
        CHECK(xbox.commandsAfterPower < 2 * 2048 + 100); // The area is read twice at most, sector by sector
        readCache(cacheAfter);
        CHECK(memcmp(cacheBefore, cacheAfter, sizeof(cacheBefore)) == 0);
    }
}

static void runSpeedTest(uint32_t commandsBeforePower) {
    uint8_t drive            = 0;

    xbox.commandsBeforePower = commandsBeforePower;
    xbox.commandsAfterPower  = 0;
    isPowerButtonPressed     = false;
    isTurnedOff              = false;
    speedTestLoops           = 0;
    writingLoops             = 0;
    clearScreen();
    TestHDDSpeed(&drive);
}

static void testSpeedTestPowerButton(void) {
    uint32_t commandCount, stopCount = 0;

    startTest("Menus: the power button during the speed test");
    resetXbox(MODCHIP_ID_V1, false);
    driveInfo[0].udmaModes = 0x3F;
    driveInfo[0].hasLBA    = true;
    driveInfo[0].isFATX    = true;
    for (int i = 0; i < sizeof(cacheBefore); i++) {
        cacheBefore[i] = i * 7 + i / 512;
    }
    CHECK(hostWriteDisk((SECTOR_CACHE3 + SECTORS_CACHE3 / 2 - 2048) * 512ULL, cacheBefore, sizeof(cacheBefore)));
    onLoop         = checkSpeedTestLoop;

    // The speeds stay the same, nothing else runs while they are measured
    buttonsIgnored = 0;
    runSpeedTest(1000000);
    CHECK(speedTestLoops > 100 && writingLoops > 10 && isTurnedOff == false && isTestingWrites() == false && buttonsIgnored == 1);
    CHECK(contains(screen, "Reading with UDMA5 : 131.0 MB/s") && contains(screen, "Writing with UDMA5 : 131.0 MB/s") && contains(screen, "right up to UDMA5. The old data on Z: is back."));

    // During any command. Two modes are enough, each one takes long here.
    driveInfo[0].udmaModes = 0x0F;
    runSpeedTest(1000000);
    commandCount = 1000000 - xbox.commandsBeforePower;
    for (uint32_t i = 1; i < commandCount; i += i < commandCount - 9000 ? 2999 : 397) {
        runSpeedTest(i);
        CHECK(isTurnedOff && contains(screen, "doesn't work") == false && contains(screen, "failed") == false && driveInfo[0].udmaFailures == 0);
        if (contains(screen, "The write test was stopped. The old data on Z: is back.")) {
            stopCount++;
        }
    }
    CHECK(stopCount > 10);
    onLoop               = NULL;
    isPowerButtonPressed = false;
}

static void testWrites(void) {
    const uint32_t middle = SECTOR_CACHE3 + SECTORS_CACHE3 / 2;
    uint8_t        drive  = 0;

    startTest("Menus: speed test with writes");
    resetXbox(MODCHIP_ID_V1, false);
    driveInfo[0].udmaModes = 0x3F;
    driveInfo[0].hasLBA    = true;
    driveInfo[0].isFATX    = true;
    for (int i = 0; i < sizeof(cacheBefore); i++) {
        cacheBefore[i] = i * 7 + i / 512;
    }
    CHECK(hostWriteDisk((middle - 2048) * 512ULL, cacheBefore, sizeof(cacheBefore)));

    for (int i = 0; i < 4; i++) {
        xbox.wrongUDMASector = i == 1 ? middle + 1000 : 0;
        xbox.badUDMASector   = i == 2 ? middle + 1000 : 0;
        xbox.udmaWrites      = 0;
        xbox.badSector       = i == 3 ? middle + 10 : 0;
        clearScreen();
        TestHDDSpeed(&drive);
        CHECK(contains(screen, "right up to UDMA5. The old data on Z: is back.") == (i == 0) && contains(screen, "The write test failed.") == (i == 1 || i == 2));
        CHECK(contains(screen, "uses PIO for this drive.") == (i == 1)); // It wrote wrong data
        driveInfo[0].udmaFailures = 0;
        CHECK(contains(screen, "\nWriting with UDMA2 : ") == (i == 0) && contains(screen, "with PIO : ") == false);
        CHECK(contains(screen, "The old data on Z: is back.") == (i != 3) && contains(screen, "Nothing was written.") == (i == 3));
        CHECK((xbox.udmaWrites == 0) == (i == 3));
        readCache(cacheAfter);
        CHECK(memcmp(cacheBefore, cacheAfter, sizeof(cacheBefore)) == 0);
    }

    // Can't be put back
    xbox.badSector     = 0;
    xbox.badUDMASector = middle + 1000;
    xbox.writesLeft    = 3;
    clearScreen();
    TestHDDSpeed(&drive);
    CHECK(contains(screen, "The write test failed.") && contains(screen, "Please format the cache drives."));

    // The test also works with the setting turned off
    resetXbox(MODCHIP_ID_V1, false);
    driveInfo[0].udmaModes            = 0x3F;
    driveInfo[0].hasLBA               = true;
    xblastSettings.OSsettings.useUDMA = 0;
    clearScreen();
    TestHDDSpeed(&drive);
    CHECK(contains(screen, "Reading with UDMA2 : 32.7 MB/s") && contains(screen, "uses PIO for this drive.\nUDMA is turned off in the system settings."));

    // Without the question, or with "No", it only reads
    for (int i = 0; i < 3; i++) {
        resetXbox(MODCHIP_ID_V1, false);
        driveInfo[0].udmaModes = i == 2 ? 0x03 : 0x3F;
        driveInfo[0].hasLBA    = true;
        driveInfo[0].isFATX    = i != 0;
        isDialogRefused        = true;
        TestHDDSpeed(&drive);
        CHECK(contains(screen, "Also test writes, on the cache drive Z:?") == (i == 1));
        CHECK(contains(screen, "Reading with UDMA2 : 32.7 MB/s") == (i != 2) && contains(screen, "This drive can't do UDMA2 or faster.") == (i == 2));
        CHECK(xbox.udmaWrites == 0 && xbox.writeCount == 0 && contains(screen, "Writing") == false);
    }
    isDialogRefused = false;
}

void testMenus(void) {
    testAllMenus();
    testHardwareEntries();
    testMainMenu();
    testMenuPlaces();
    testDriveEntries();
    testFormatThread();
    testPartitionMenus();
    testPartitionFreeSpace();
    testRefresh();
    testUncommittedChanges();
    testBanks();
    testToggles();
    testSMBusCount();
    testDeveloperPages();
    testSMBusAddress();
    testSMBusRead();
    testUnlock();
    testStaticAddresses();
    testMenuButtons();
    testMenuScrolling();
    testScrollBar();
    testCentering();
    testCenteredText();
    testTable();
    testValueColumn();
    testConfirmDialog();
    testCancel();
    testSpeed();
    testFastModes();
    testWrites();
    testSpeedTestPowerButton();
    testFreeStacks();
#ifdef DEV_FEATURES
    testRevert();
#endif
}
