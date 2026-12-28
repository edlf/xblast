// The icons are only listed here, not drawn.
#include "FlashDriver.h"
#include "FlashMenuActions.h"
#include "fakeFlash.h"
#include "fakes.h"
#include "tests.h"
#include "xblast/menu/iconmenu/IconMenu.c"
#include "xblast/menu/iconmenu/IconMenuInit.c"
#include "xblast/settings/xblastSettingsImportExport.h"

#define KB 1024

static const char *getIcons(void) {
    static char text[1000];
    const ICON *previous = NULL;

    text[0]              = '\0';
    generateIconMenuStructure();
    for (const ICON *icon = firstIcon; icon != NULL; previous = icon, icon = icon->nextIcon) {
        CHECK(icon->previousIcon == previous);
        sprintf(&text[strlen(text)], "%s;", icon->szCaption);
    }
    return text;
}

// What BootResetAction() does, up to the menu
static void startOS(void) {
    _LPCmodSettings    settings;
    _settingsPtrStruct pointers;

    Flash_Init();
    identifyModchipHardware();
    bootReadXBlastOSSettings();
    setCFGFileTransferPtr(&LPCmodSettings, &settingsPtrStruct);
    if (areSettingsInFlash() == false) {
        setCFGFileTransferPtr(&settings, &pointers);
        if (LPCMod_ReadCFGFromHDD(&settings, &pointers) == 0) {
            importNewSettingsFromCFGLoad(&settings);
        }
    }
    XeniumBanks_scan();
    IconMenuFree(); // The ones of the previous start
    IconMenuInit();
}

static bool hasIcon(const char *caption) {
    return contains(getIcons(), caption);
}

static void testErasedBank(void) {
    static const unsigned char activeBanks[] = {BNKOS, FlashBank_Xenium512Bank2, FlashBank_Xenium256Bank3};
    FlashBank                  bank          = FlashBank_Xenium512Bank2;

    startTest("Icon menu: an erased bank is gone, also once restarted");
    for (int options = 0; options < 12; options++) {
        resetXbox(NO_MODCHIP, options & 1);
        resetXeniumFlash((options & 2) ? 3 : 1);
        // Two BIOS of 512KB
        for (int i = 0; i < 1024 * KB; i++) {
            flashMemory[i] = (i * 7 + (i >> 8) * (i < 512 * KB ? 1 : 3)) | 0x40;
        }
        memcpy(&flashMemory[0], "\x09\x00\x00\xFF\x08\x00\x00\xFF", 8);
        memcpy(&flashMemory[512 * KB], "\x09\x00\x00\xFF\x08\x00\x00\xFF", 8);
        formatDisk();
        startOS();
        LPCmodSettings.OSsettings.activeBank = activeBanks[options / 4];
        CHECK(LPCMod_SaveCFGToHDD() == 0);
        startOS();
        CHECK(LPCmodSettings.OSsettings.activeBank == (areSettingsInFlash() ? BNKOS : activeBanks[options / 4])); // Not in this file then
        CHECK(hasIcon("Boot 512KB bank 2;") && hasIcon("Boot OnBoard BIOS;Menu;"));

        eraseBank(&bank);
        for (int restart = 0; restart < 3; restart++) {
            CHECK(hasIcon("512KB bank 2") == false && hasIcon("256KB bank 3") == false && hasIcon("256KB bank 4") == false);
            CHECK(hasIcon("1MB bank") == false && hasIcon("Boot OnBoard BIOS;Menu;"));
            CHECK(hasIcon("Boot 512KB bank 1;") == (isXBE() || (options & 2) == 0)); // Unless we run from there
            startOS();
        }
    }
    IconMenuFree();
}

void testIconMenu(void) {
    testErasedBank();
}
