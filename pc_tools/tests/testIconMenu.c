// SPDX-License-Identifier: GPL-2.0-or-later

#include "FlashDriver.h"
#include "FlashMenuActions.h"
#include "fakeFlash.h"
#include "fakes.h"
#include "flashImage.h"
#include "tests.h"
#include "xblast/PowerManagement.h"
#include "xblast/settings/xblastSettingsImportExport.h"

// What IconMenu.c uses, to replace some of it
#include "BootVideo.h"
#include "Icons.h"
#include "MenuActions.h"
#include "drivers/usb/sys/xpad.h"
#include "lib/misc/backgroundTasks.h"
#include "lib/misc/print.h"
#include "lib/time/timeManagement.h"
#include "memory_layout.h"
#include "stdio.h"
#include "string.h"
#include "video.h"
#include "xblast/menu/misc/ScrollBar.h"
#include "xblast/modchip/BootLCD.h"
#include <stdarg.h>

#define PROMPT_TOP (vmode.ymargin + 116)

static char        icons[200];  // "[" and "]" around the selected one. If there are more: index of the first one, "/" and how many.
static char        prompt[100]; // Above the icons
static char        hint[100];   // Below it
static char        footer[100];
static const char* networkStatus = "";
static uint32_t    drawCount;
static char        texts[500]; // Next to the icons: "text at position;", from the top of the icon
static char        lcdLines[4][30];
static char        opened[100];  // Everything that was opened, and when
static const char* presses;      // One for each step: u, d, A, X, S (start), n (network is ready), or a space for none
static uint32_t    menuTime;     // In ms
static uint32_t    stepTime;     // Added for each step
static uint32_t    iconPosition; // Top of the last one
static bool        isScreenSaved;
static bool        isSafeModeSet;
static uint8_t     themeFromMenu; // Chosen while the menu was open
static uint32_t    headersDrawn;
static uint32_t    networkCount; // How often the network was updated
static uint32_t    keptOnCount;  // How often the screen saver was held back
static intptr_t    afterMenu[5];

static void        nextStep(void) {
    menuTime += stepTime;
    if (*presses == '\0') {
        __builtin_longjmp(afterMenu, 1); // Only ends in the tests
    }
    if (*presses == 'n') {
        networkStatus = "192.168.100.200";
    }
    presses++;
}

bool isButtonPressed(uint8_t button) {
    const char key = presses[-1];

    return (button == TRIGGER_XPAD_PAD_UP && key == 'u') || (button == TRIGGER_XPAD_PAD_DOWN && key == 'd') || (button == TRIGGER_XPAD_KEY_A && key == 'A') ||
           (button == TRIGGER_XPAD_KEY_X && key == 'X');
}

bool isStatePressed(uint8_t state) {
    return state == XPAD_STATE_START && presses[-1] == 'S';
}

static uint32_t getMenuTime(void) {
    return menuTime;
}

static void drawFakeIcon(IconPicture picture, int left, int top, uint8_t opacity) {
    static const char names[] = {[ICON_MENU] = 'M', [ICON_TSOP] = 'T', [ICON_BANK_256KB] = '2', [ICON_BANK_512KB] = '5', [ICON_BANK_1MB] = '1'};

    CHECK(left >= 0 && left + ICON_WIDTH <= vmode.width);
    CHECK(top >= 0 && top + ICON_HEIGHT <= vmode.height - 54); // Above the last texts
    sprintf(&icons[strlen(icons)], opacity == 0xff ? "[%c]" : "%c", names[picture]);
    iconPosition = top;
}

static void printText(const char* format, ...) {
    char*   end = &texts[strlen(texts)];
    va_list arguments;

    CHECK(textX == vmode.xmargin + MAIN_MENU_MARGIN + ICON_WIDTH + 12);
    va_start(arguments, format);
    vsprintf(end, format, arguments);
    va_end(arguments);
    sprintf(&end[strlen(end)], " at %u;", textY - iconPosition);
}

static void drawFakeScrollBar(uint32_t left, uint32_t top, uint32_t height, uint32_t first, uint32_t visibleCount, uint32_t count) {
    CHECK(left + SCROLL_BAR_WIDTH <= vmode.width && top + height <= vmode.height - 54);
    if (count > visibleCount) {
        sprintf(&icons[strlen(icons)], "%u/%u ", first, count);
    }
}

static void printPrompt(int y, const char* format, ...) {
    va_list arguments;

    // The first text is the one at the bottom
    if (y == vmode.height - 30) {
        icons[0]  = '\0';
        prompt[0] = '\0';
        hint[0]   = '\0';
        texts[0]  = '\0';
        drawCount++;
        va_start(arguments, format);
        vsprintf(footer, format, arguments);
        va_end(arguments);
        return;
    }
    CHECK(y == PROMPT_TOP || y == vmode.height - 54);
    va_start(arguments, format);
    vsprintf(y == PROMPT_TOP ? prompt : hint, format, arguments);
    va_end(arguments);
}

static void printMenuLCD(uint8_t line, bool centered, const char* text) {
    strcpy(lcdLines[line], text);
}

static void clearMenuLCD(uint8_t line) {
    lcdLines[line][0] = '\0';
}

static void sendLCDCommand(uint8_t command) {
    CHECK(command == DISP_CLEAR);
    memset(lcdLines, 0, sizeof(lcdLines));
}

static void sendLCDText(void) {
}

void saveScreen(void) {
    isScreenSaved = true;
}

void restoreScreen(void) {
    CHECK(isScreenSaved);
}

// Neither of them boots, as if the settings couldn't be saved
static void openBank(void* bank) {
    sprintf(&opened[strlen(opened)], "%02X%s at %u;", *(uint8_t*)bank, isSafeModeSet ? " safe" : "", menuTime);
}

static void openMenu(void* menu) {
    sprintf(&opened[strlen(opened)], "Menu at %u;", menuTime);
    xblastSettings.OSsettings.theme = themeFromMenu;
}

static void setFakeSafeMode(bool isSafeMode) {
    isSafeModeSet = isSafeMode;
}

static void drawFakeHeader(void) {
    isScreenSaved = false;
    headersDrawn++;
}

static void keepMenuOn(void) {
    keptOnCount++;
}

static void updateMenuNetwork(void) {
    networkCount++;
}

static const char* getMenuNetworkStatus(void) {
    return networkStatus;
}

static LCDState menuLCD;

#define runBackgroundTasks           nextStep
#define updateNetwork                updateMenuNetwork
#define getNetworkStatus             getMenuNetworkStatus
#define printMainMenuHeader          drawFakeHeader
#define keepScreenOn                 keepMenuOn
#define getMS                        getMenuTime
#define drawIcon                     drawFakeIcon
#define drawScrollBar                drawFakeScrollBar
#define centerScreenPrintk           printPrompt
#define printk                       printText
#define xLCD                         menuLCD
#define WriteLCDLine                 printMenuLCD
#define WriteLCDClearLine            clearMenuLCD
#define WriteLCDCommand              sendLCDCommand
#define finishLCDText                sendLCDText
#define assertBankScriptExecBankBoot openBank
#define assertBankScriptExecTSOPBoot openBank
#define AdvancedMenu                 openMenu
#define smcSetSafeMode               setFakeSafeMode
#include "xblast/menu/iconmenu/IconMenu.c"
#include "xblast/menu/iconmenu/IconMenuInit.c"
#undef printk

#define KB 1024

static void freeIcon(ICON** icon) {
    free(*icon);
    *icon = NULL;
}

static void freeIcons(void) {
    if (advancedMenuIcon != NULL) {
        freeTextMenuAllocMem(advancedMenuIcon->actionData);
    }
    freeIcon(&advancedMenuIcon);
    freeIcon(&bank512KBIcon);
    freeIcon(&bank256KBIcon);
    freeIcon(&splitTSOPBank0Icon);
    freeIcon(&splitTSOPBank1Icon);
    freeIcon(&fullTSOPBankIcon);
    for (int i = 0; i < USER_BANK_COUNT_MAX; i++) {
        freeIcon(&userBankIcons[i]);
    }
    selectedIcon = NULL;
}

static const char* getIcons(void) {
    static char text[1000];
    const ICON* previous = NULL;

    text[0]              = '\0';
    listIcons();
    for (const ICON* icon = firstIcon; icon != NULL; previous = icon, icon = icon->nextIcon) {
        CHECK(icon->previousIcon == previous);
        if (icon->name == NULL) {
            sprintf(&text[strlen(text)], "Boot %s;", getBankName(icon->bankID));
        } else {
            sprintf(&text[strlen(text)], "%s;", icon->name);
        }
    }
    return text;
}

// What BootResetAction() does, up to the menu
static void startOS(void) {
    XBlastSettings settings;

    Flash_Init();
    identifyModchipHardware();
    bootReadXBlastOSSettings();
    if (areSettingsInFlash() == false) {
        if (readSettingsFile(&settings) == 0) {
            importNewSettingsFromCFGLoad(&settings);
        }
    }
    UserBanks_scan();
    freeIcons(); // The ones of the previous start
    IconMenuInit();
}

static bool hasIcon(const char* caption) {
    return contains(getIcons(), caption);
}

static void testErasedBank(void) {
    static const uint8_t activeBanks[] = {BNKOS, FlashBank_Xenium512Bank2, FlashBank_Xenium256Bank3};
    FlashBank            bank          = FlashBank_Xenium512Bank2;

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
        xblastSettings.OSsettings.activeBank = activeBanks[options / 4];
        CHECK(saveSettingsFile() == 0);
        startOS();
        CHECK(xblastSettings.OSsettings.activeBank == (areSettingsInFlash() ? BNKOS : activeBanks[options / 4])); // Not in this file then
        CHECK(hasIcon("Boot 512KB bank 2;") && hasIcon("Boot OnBoard BIOS;Menu;"));

        eraseBank(&bank);
        for (int restart = 0; restart < 3; restart++) {
            CHECK(hasIcon("512KB bank 2") == false && hasIcon("256KB bank 3") == false && hasIcon("256KB bank 4") == false);
            CHECK(hasIcon("1MB bank") == false && hasIcon("Boot OnBoard BIOS;Menu;"));
            CHECK(hasIcon("Boot 512KB bank 1;") == (isXBE() || (options & 2) == 0)); // Unless we run from there
            startOS();
        }
    }
    freeIcons();
}

// Returns the icons that are shown at the end
static const char* runMenu(const char* steps, uint32_t time) {
    memset(lcdLines, 0, sizeof(lcdLines));
    opened[0]     = '\0';
    presses       = steps;
    isScreenSaved = false;
    stepTime      = time;
    menuTime      = 5000;
    freeIcons();
    IconMenuInit();
    if (__builtin_setjmp(afterMenu) == 0) {
        IconMenu();
    }
    return icons;
}

static void startMenu(uint16_t modchip, uint8_t activeBank, uint8_t timeout) {
    resetXbox(modchip, false);
    xblastSettings.OSsettings.activeBank  = activeBank;
    xblastSettings.OSsettings.bootTimeout = timeout;
    xblastSettings.OSsettings.TSOPcontrol = 0;
    xblastSettings.OSsettings.TSOPhide    = 0;
    menuLCD.enable                        = 1;
}

static void testSelection(void) {
    startTest("Icon menu: selection");
    startMenu(MODCHIP_ID_V1, BNK512, 0);
    CHECK(strcmp(runMenu("", 0), "[5]2TM") == 0);
    CHECK(strcmp(runMenu("u", 0), "52T[M]") == 0); // Around to the last one
    CHECK(strcmp(runMenu("d", 0), "5[2]TM") == 0);
    CHECK(strcmp(runMenu("dd", 0), "52[T]M") == 0);
    CHECK(strcmp(runMenu("ddd", 0), "52T[M]") == 0 && iconPosition == 160 + 3 * ICON_HEIGHT);
    CHECK(strcmp(runMenu("dddd", 0), "[5]2TM") == 0);
    CHECK(strcmp(runMenu("uuuuu", 0), "52T[M]") == 0);
    CHECK(strcmp(runMenu("dddu", 0), "52[T]M") == 0);
    CHECK(strcmp(opened, "") == 0 && strcmp(prompt, "\2Please select from menu \2") == 0);

    // The active bank is selected at first
    startMenu(MODCHIP_ID_V1, BNK256, 0);
    CHECK(strcmp(runMenu("", 0), "5[2]TM") == 0);
    startMenu(MODCHIP_ID_V1, BNKFULLTSOP, 0);
    CHECK(strcmp(runMenu("", 0), "52[T]M") == 0);
    CHECK(strcmp(runMenu("dAuAS", 1), "52[T]M") == 0 && strcmp(opened, "Menu at 5002;00 at 5004;00 at 5005;") == 0);
    xblastSettings.OSsettings.TSOPcontrol = 1;
    xblastSettings.OSsettings.activeBank  = BNKTSOPSPLIT1;
    CHECK(strcmp(runMenu("A", 0), "1/5 2T[T]M") == 0 && strcmp(opened, "18 at 5000;") == 0);

    // It has no icon
    xblastSettings.OSsettings.TSOPhide = 1;
    CHECK(strcmp(runMenu("", 0), "[5]2M") == 0);
    startMenu(NO_MODCHIP, BNK512, 0);
    CHECK(strcmp(runMenu("", 0), "[T]M") == 0 && iconPosition == 160 + ICON_HEIGHT && prompt[0] != '\0');

    // Only the menu
    xblastSettings.OSsettings.TSOPhide = 1;
    CHECK(strcmp(runMenu("dud", 0), "[M]") == 0);
}

static void testText(void) {
    startTest("Icon menu: the name of the BIOS, and its bank below");
    startMenu(MODCHIP_ID_V1, BNK512, 0);
    runMenu("", 0);
    CHECK(strcmp(texts, "Boot 512KB bank at 24;Boot 256KB bank at 24;Boot OnBoard BIOS at 24;Menu at 24;") == 0);
    strcpy(xblastSettings.OSsettings.biosName256Bank, "Evox M8+");
    strcpy(xblastSettings.OSsettings.biosNameTSOPFullSplit0, "Stock");
    runMenu("", 0);
    CHECK(strcmp(texts, "Boot 512KB bank at 24;Evox M8+ at 14;256KB bank at 34;Stock at 14;OnBoard BIOS at 34;Menu at 24;") == 0);
    xblastSettings.OSsettings.TSOPcontrol = 1;
    runMenu("dd", 0);
    CHECK(contains(texts, "Stock at 14;OnBoard Bank0 at 34;Boot OnBoard Bank1 at 24;"));

    // The names of PrometheOS
    resetXbox(NO_MODCHIP, false);
    resetXeniumFlash(1);
    formatDisk();
    startOS();
    UserBanks_addToList(1, "iND-BiOS 5003");
    xblastSettings.OSsettings.activeBank = BNKOS;
    runMenu("", 0);
    CHECK(contains(texts, "iND-BiOS 5003 at 14;256KB bank 2 at 34;"));
    freeIcons();
}

// Started from 256KB bank 1
static void testOwnBank(void) {
    startTest("Icon menu: the bank XBlast OS runs from");
    resetXbox(NO_MODCHIP, false);
    resetXeniumFlash(3);
    memset(flashMemory, 0xFF, 1024 * KB);
    makeOSImage();
    memcpy(flashMemory, image, 256 * KB);
    memcpy(&flashMemory[256 * KB], image, 256 * KB);
    flashMemory[512 * KB - 1] ^= 1; // Another version
    formatDisk();
    startOS();
    menuLCD.enable = 0;
    CHECK(strcmp(runMenu("", 0), "2[2]TM") == 0); // It isn't selected at first
    CHECK(contains(texts, "XBlast OS at 14;256KB bank 1 at 34;XBlast OS at 14;256KB bank 2 at 34;"));
    CHECK(strcmp(runMenu("uA", 0), "[2]2TM") == 0 && strcmp(opened, "93 at 5000;") == 0);

    // It would start itself again and again
    xblastSettings.OSsettings.bootTimeout = 3;
    xblastSettings.OSsettings.activeBank  = FlashBank_Xenium256Bank1;
    runMenu("          ", 1000);
    CHECK(strcmp(opened, "") == 0 && contains(prompt, "(") == false);
    xblastSettings.OSsettings.activeBank = FlashBank_Xenium256Bank2;
    runMenu("          ", 1000);
    CHECK(strcmp(opened, "94 at 8000;") == 0);
    freeIcons();
}

static void testLongList(void) {
    startTest("Icon menu: more icons than fit on the screen");
    startMenu(MODCHIP_ID_V1, BNK512, 0);
    xblastSettings.OSsettings.TSOPcontrol = 1;
    CHECK(strcmp(runMenu("", 0), "0/5 [5]2TT") == 0);
    CHECK(strcmp(runMenu("d", 0), "0/5 5[2]TT") == 0);
    CHECK(strcmp(runMenu("dd", 0), "0/5 52[T]T") == 0);
    CHECK(strcmp(runMenu("ddd", 0), "1/5 2T[T]M") == 0);
    CHECK(strcmp(runMenu("dddd", 0), "1/5 2TT[M]") == 0);
    CHECK(strcmp(runMenu("dddduuuu", 0), "0/5 [5]2TT") == 0);
    CHECK(strcmp(runMenu("u", 0), "1/5 2TT[M]") == 0 && strcmp(runMenu("ud", 0), "0/5 [5]2TT") == 0);

    // They fit on a bigger one
    vmode.width  = 1280;
    vmode.height = 720;
    CHECK(strcmp(runMenu("dddd", 0), "52TT[M]") == 0);
    vmode.width  = 640;
    vmode.height = 480;
}

static void testTheme(void) {
    startTest("Icon menu: a theme that was changed in the menu");
    startMenu(MODCHIP_ID_V1, BNK512, 0);
    headersDrawn  = 0;
    themeFromMenu = 0;
    CHECK(strcmp(runMenu("dddA", 0), "52T[M]") == 0 && headersDrawn == 0);
    themeFromMenu = 3;
    CHECK(strcmp(runMenu("dddAA", 0), "52T[M]") == 0 && headersDrawn == 1); // Not again the second time
    themeFromMenu = 0;
}

static void testNetworkStatus(void) {
    startTest("Icon menu: network status");
    startMenu(MODCHIP_ID_V1, BNK256, 0);
    networkStatus = "";
    runMenu("  ", 1000);
    CHECK(footer[0] == 'v' && contains(footer, "      ") == false); // No gap for it

    // It changes while the menu is on the screen. Only drawn again then.
    drawCount = 0;
    runMenu("  n   ", 1000);
    CHECK(contains(footer, "   192.168.100.200") && drawCount == 2);
    networkStatus = "";
    freeIcons();
}

static void testCountdown(void) {
    startTest("Icon menu: countdown");
    startMenu(MODCHIP_ID_V1, BNK256, 3);
    runMenu("", 0);
    CHECK(contains(prompt, "(3)") && strcmp(lcdLines[1], "256KB bank") == 0 && strcmp(lcdLines[2], "Auto boot in 3s") == 0);
    runMenu(" ", 1000);
    CHECK(contains(prompt, "(2)") && strcmp(lcdLines[2], "Auto boot in 2s") == 0);
    runMenu("  ", 1499);
    CHECK(contains(prompt, "(1)") && strcmp(opened, "") == 0);

    // The screen stays on until it's over
    keptOnCount  = 0;
    networkCount = 0;
    runMenu("  ", 1000);
    CHECK(keptOnCount == 2 && networkCount == 0); // The network only starts if no bank is booted
    runMenu("u         ", 1000);
    CHECK(keptOnCount == 2 && networkCount == 9);

    // Only once, even if it doesn't boot
    runMenu("          ", 1000);
    CHECK(strcmp(opened, "86 at 8000;") == 0 && contains(prompt, "(") == false && lcdLines[2][0] == '\0');
    runMenu(" A        ", 1000);
    CHECK(strcmp(opened, "86 at 7000;") == 0);

    // Up and down stop it
    runMenu("u         ", 1000);
    CHECK(strcmp(opened, "") == 0 && contains(prompt, "(") == false && strcmp(lcdLines[1], "512KB bank") == 0 && lcdLines[2][0] == '\0');
    xblastSettings.OSsettings.activeBank = BNK512;
    runMenu("u         ", 1000);
    CHECK(strcmp(opened, "") == 0 && contains(prompt, "(") == false);

    // Nothing to boot
    xblastSettings.OSsettings.activeBank = BNKOS;
    runMenu("          ", 1000);
    CHECK(strcmp(opened, "") == 0 && contains(prompt, "(") == false);
    xblastSettings.OSsettings.activeBank = BNKFULLTSOP;
    xblastSettings.OSsettings.TSOPhide   = 1;
    runMenu("          ", 1000);
    CHECK(strcmp(opened, "") == 0);
    xblastSettings.OSsettings.TSOPhide = 0;
    runMenu("          ", 1000);
    CHECK(strcmp(opened, "00 at 8000;") == 0);
    freeIcons();
}

static void testSafeMode(void) {
    startTest("Icon menu: safe mode");
    startMenu(MODCHIP_ID_V1, BNK512, 0);
    runMenu("X", 1);
    CHECK(strcmp(opened, "84 safe at 5001;") == 0 && isSafeModeSet == false);
    runMenu("dXAX", 1); // Only the ones with X
    CHECK(strcmp(opened, "86 safe at 5002;86 at 5003;86 safe at 5004;") == 0);
    CHECK(contains(hint, "X: boot in safe mode"));

    // The menu has no safe mode
    runMenu("uX", 1);
    CHECK(strcmp(opened, "") == 0 && hint[0] == '\0');
    runMenu("uXA", 1);
    CHECK(strcmp(opened, "Menu at 5003;") == 0);

    // Not after the countdown, except with X
    startMenu(MODCHIP_ID_V1, BNK256, 3);
    runMenu("     ", 1000);
    CHECK(strcmp(opened, "86 at 8000;") == 0);
    runMenu(" X      ", 1000);
    CHECK(strcmp(opened, "86 safe at 7000;") == 0);
    freeIcons();
}

void testIconMenu(void) {
    testErasedBank();
    testSelection();
    testText();
    testOwnBank();
    testLongList();
    testTheme();
    testCountdown();
    testNetworkStatus();
    testSafeMode();
}
