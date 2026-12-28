#include "BootEEPROM.h"
#include "BootFATX.h"
#include "HDDMenuActions.h"
#include "MenuActions.h"
#include "MenuInits.h"
#include "ModchipMenuActions.h"
#include "ToolsMenuActions.h"
#include "UncommittedChangesMenuActions.h"
#include "VideoMenuActions.h"
#include "boot.h"
#include "fakes.h"
#include "lib/LPCMod/BootLPCMod.h"
#include "lpcmod_v1.h"
#include "string.h"
#include "tests.h"
#include "xblast/settings/xblastSettings.h"
#include "xblast/settings/xblastSettingsChangeTracker.h"
#include "xblast/settings/xblastSettingsDefs.h"

void HDDOperationsMenuDynamic(void *drive);
void HDDSMARTOperationsMenuDynamic(void *drive);
void HDDFormatMenuDynamic(void *drive);
void HDDLockUnlockMenuDynamic(void *drive);

// Entries that open another menu
static void (*const openers[])(void *) = {
    DrawChildTextMenu,
    openSystemMenu,
    BankSelectDynamic,
    TSOPBankSelectMenuDynamic,
    XBlastScriptMenuDynamic,
    UncommittedChangesMenuDynamic,
    HDDOperationsMenuDynamic,
    HDDSMARTOperationsMenuDynamic,
    HDDFormatMenuDynamic,
    HDDLockUnlockMenuDynamic,
    LargeHDDMenuDynamic,
    warningDisplayEepromEditMenu,
};

// Checks a menu and all the ones that can be opened from it
static void walkMenu(TEXTMENU *menu) {
    TEXTMENUITEM *previous = NULL;

    CHECK(menu->szCaption[0] != '\0');
    CHECK(menu->firstMenuItem != NULL);
    for (TEXTMENUITEM *item = menu->firstMenuItem; item != NULL; previous = item, item = item->nextMenuItem) {
        CHECK(item->previousMenuItem == previous);
        CHECK(item->szCaption[0] != '\0');
        CHECK((item->functionLeftPtr == NULL) == (item->functionRightPtr == NULL));
        CHECK(item->functionLeftPtr == NULL || item->szParameter[0] != '\0');
        CHECK(item->dataPtrAlloc == false || item->functionDataPtr != NULL);

        for (int i = 0; i < sizeof(openers) / sizeof(openers[0]); i++) {
            if (item->functionPtr == openers[i]) {
                item->functionPtr(item->functionDataPtr);
            }
        }
    }
}

static void showAllMenus(void) {
    clearScreen();
    onMenu = walkMenu;
    DrawChildTextMenu(TextMenuInit());
    onMenu = NULL;
}

static void testAllMenus(void) {
    static const unsigned short modchips[] = {SYSCON_ID_V1, SYSCON_ID_V1_TSOP, SYSCON_ID_XT, SYSCON_ID_XT_TSOP, SYSCON_ID_XX1, SYSCON_ID_XXOPX, SYSCON_ID_X3, SYSCON_ID_XENIUM, NO_MODCHIP};

    startTest("Menus: every menu, with different hardware");
    for (int i = 0; i < sizeof(modchips) / sizeof(modchips[0]); i++) {
        for (unsigned int options = 0; options < 32; options++) {
            resetXbox(modchips[i], options & 1);
            xbox.canSplitTSOP                     = options & 2;
            LPCmodSettings.OSsettings.TSOPcontrol = (options & 2) != 0;
            LPCmodSettings.flashScript.scriptSize = (options & 4) ? 5 : 0;
            if (options & 4) {
                memset(&LPCmodSettings.bakeeprom, 0xFF, sizeof(EEPROMDATA));
                fSpecialEdition = SYSCON_ID_V1_PRE_EDITION;
            }

            for (int drive = 0; drive < 2; drive++) {
                tsHarddiskInfo *info          = &tsaHarddiskInfo[drive];
                info->m_fDriveExists          = drive == 0 || (options & 8);
                info->m_fAtapi                = drive == 1 && (options & 16);
                info->m_securitySettings      = options & 3;
                info->m_fHasSMARTcapabilities = (options & 4) != 0;
                info->m_fSMARTEnabled         = (options & 8) != 0;
                info->m_fHasPartitionTable    = (options & 16) ? -1 : 0;
                info->m_dwCountSectorsTotal   = (options & 8) ? 4000000000ULL : SECTOR_EXTEND;
            }
            if (options == 16) {
                tsaHarddiskInfo[0].m_fDriveExists = 0;
            }
            showAllMenus();
        }
    }
}

static void testHardwareEntries(void) {
    startTest("Menus: entries that depend on the hardware");
    resetXbox(SYSCON_ID_V1, false);
    showAllMenus();
    CHECK(contains(menusShown, "XBlast settings") && contains(menusShown, "<Select flash bank>"));
    CHECK(contains(menusShown, "Save EEPROM to modchip;Restore EEPROM from modchip;"));
    CHECK(contains(menusShown, "<Flash menu : 256KB bank>HDD/USB;") && contains(menusShown, "Dump BIOS to HDD/USB;Erase bank;<Flash menu : OS bank>"));
    CHECK(contains(menusShown, "Exit XBlast") == false);
    CHECK(contains(menusShown, "Run script from HDD/USB;Save script to flash;Enable Boot script"));

    // Files can also come from a USB drive
    tsaHarddiskInfo[0].m_fDriveExists = 0;
    showAllMenus();
    CHECK(contains(menusShown, "Run script from HDD/USB;Save script to flash;") && contains(menusShown, ">HDD/USB;"));
    CHECK(contains(menusShown, "Restore from file;") && contains(menusShown, "Dump EEPROM to HDD/USB;") && contains(menusShown, "Dump BIOS to HDD/USB;"));
    tsaHarddiskInfo[0].m_fDriveExists = 1;

    memset(&LPCmodSettings.bakeeprom, 0xFF, sizeof(EEPROMDATA));
    showAllMenus();
    CHECK(contains(menusShown, "Save EEPROM to modchip;Edit EEPROM content;"));

    // Nothing can be saved
    resetXbox(NO_MODCHIP, true);
    showAllMenus();
    CHECK(contains(menusShown, "XBlast settings") == false && contains(menusShown, "Save EEPROM to modchip") == false && contains(menusShown, "Erase bank") == false);
    CHECK(contains(menusShown, "Exit XBlast") && contains(menusShown, "Save script to flash") == false);
}

static void testUncommittedChanges(void) {
    startTest("Menus: uncommitted changes");
    resetXbox(SYSCON_ID_V1, false);
    UncommittedChangesMenuDynamic(NULL);
    CHECK(contains(menusShown, "No uncommitted change."));

    clearScreen();
    wipeEEPromUserSettings(NULL);
    LPCmodSettings.OSsettings.Quickboot ^= 1;
    LPCmodSettings.flashScript.scriptSize = 5;
    LPCmodSettings.bakeeprom.MACAddress[0] ^= 1;
    UncommittedChangesMenuDynamic(NULL);
    CHECK(contains(menusShown, "Boot script in flash modified;Backup EEPROM modified;SystemSettings=;"));
    CHECK(contains(menusShown, "No uncommitted change.") == false);
}

static void testBanks(void) {
    static const unsigned char order[2][5] = {
        { BNKOS, BNK512,        BNK256,   BNKFULLTSOP, BNKOS},
        {BNK512, BNK256, BNKTSOPSPLIT0, BNKTSOPSPLIT1, BNKOS}
    };
    char text[MENUCAPTIONSIZE + 1];

    startTest("Menus: banks");
    resetXbox(SYSCON_ID_V1_TSOP, false);
    for (int split = 0; split < 2; split++) {
        LPCmodSettings.OSsettings.TSOPcontrol = split;
        LPCmodSettings.OSsettings.activeBank  = order[split][0];
        LPCmodSettings.OSsettings.altBank     = order[split][0];
        for (int i = 1; i < 5; i++) {
            incrementActiveBank(text);
            CHECK(LPCmodSettings.OSsettings.activeBank == order[split][i]);
            CHECK(strcmp(text, getSpecialSettingString(SpecialSettingsPtrArrayIndexName_ActiveBank, order[split][i])) == 0);
            incrementAltBank(text);
            CHECK(LPCmodSettings.OSsettings.altBank == order[split][i]);
        }
        for (int i = 3; i >= 0; i--) {
            decrementActiveBank(text);
            CHECK(LPCmodSettings.OSsettings.activeBank == order[split][i]);
        }
    }

    // Banks without a name use the text of the setting
    LPCmodSettings.OSsettings.biosName512Bank[0]        = '\0';
    LPCmodSettings.OSsettings.biosNameTSOPFullSplit0[0] = '\0';
    LPCmodSettings.OSsettings.TSOPcontrol               = 0;
    CHECK(strcmp(LPCMod_LCDBankString(BNK512), getSpecialSettingString(SpecialSettingsPtrArrayIndexName_ActiveBank, BNK512)) == 0);
    CHECK(strcmp(LPCMod_LCDBankString(BNKTSOPSPLIT0), getSpecialSettingString(SpecialSettingsPtrArrayIndexName_ActiveBank, BNKFULLTSOP)) == 0);
    CHECK(strcmp(LPCMod_LCDBankString(BNKOS), "Menu") == 0);
    strcpy(LPCmodSettings.OSsettings.biosName512Bank, "12345678901234567890");
    CHECK(strcmp(LPCMod_LCDBankString(BNK512), "12345678901234567890") == 0);
}

static void testToggles(void) {
    char text[MENUCAPTIONSIZE + 1];

    startTest("Menus: Yes/No settings");
    resetXbox(SYSCON_ID_V1, false);
    eeprom.VideoFlags[2] = EEPROM_VidScreenLetterbox | EEPROM_VidResolutionEnable720p;
    toggle480p(text);
    CHECK(strcmp(text, "Yes") == 0);
    toggle720p(text);
    CHECK(strcmp(text, "No") == 0);
    toggle1080i(text);
    CHECK(strcmp(text, "Yes") == 0);
    CHECK(eeprom.VideoFlags[2] == (EEPROM_VidScreenLetterbox | EEPROM_VidResolutionEnable480p | EEPROM_VidResolutionEnable1080i));

    LPCmodSettings.OSsettings.Quickboot = 1;
    toggleQuickboot(text);
    CHECK(strcmp(text, "No") == 0 && LPCmodSettings.OSsettings.Quickboot == 0);
}

#ifdef DEV_FEATURES
static unsigned int menusOpened;

static void         revertFirstEntry(TEXTMENU *menu) {
    TEXTMENUITEM *item = menu->firstMenuItem;

    if (++menusOpened < 10 && item->functionPtr != NULL) {
        item->functionPtr(item->functionDataPtr);
    }
}

static void testRevert(void) {
    startTest("Menus: reverting all the changes one by one");
    resetXbox(SYSCON_ID_V1, false);
    LPCmodSettings.OSsettings.staticIP[2] = 9;
    LPCmodSettings.flashScript.scriptSize = 5;
    LPCmodSettings.bakeeprom.MACAddress[0] ^= 1;
    setGameRegionValue(EEPROM_XBERegionJapan);
    eeprom.SerialNumber[0] ^= 1;
    EepromCRC(eeprom.Checksum2, eeprom.SerialNumber, 0x28);

    menusOpened = 0;
    onMenu      = revertFirstEntry;
    UncommittedChangesMenuDynamic(NULL);
    CHECK(menusOpened == 6); // 5 changes, and the empty menu
    CHECK(memcmp(&LPCmodSettings, &LPCmodSettingsOrigFromFlash, sizeof(LPCmodSettings)) == 0);
    CHECK(memcmp(&eeprom, &origEeprom, sizeof(eeprom)) == 0);
}
#endif

void testMenus(void) {
    testAllMenus();
    testHardwareEntries();
    testUncommittedChanges();
    testBanks();
    testToggles();
#ifdef DEV_FEATURES
    testRevert();
#endif
}
