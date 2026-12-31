// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * Redesigned icon menu, allowing icons to be added/removed at runtime.
 * 02/10/04 - David Pye dmp@davidmpye.dyndns.org
 *
 * The icons are made in IconMenuInit.c, and listIcons() chooses the ones that are shown.
 */

#include "IconMenu.h"
#include "BootVideo.h"
#include "WebServerOps.h"
#include "boot.h"
#include "config.h"
#include "drivers/usb/sys/xpad.h"
#include "drivers/video/ScreenSaver.h"
#include "gitHash.h"
#include "i2c.h"
#include "lib/misc/backgroundTasks.h"
#include "lib/misc/print.h"
#include "lib/time/timeManagement.h"
#include "string.h"
#include "video.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/menu/misc/ScrollBar.h"
#include "xblast/modchip/BootLCD.h"
#include "xblast/modchip/ModchipBanks.h"
#include "xblast/modchip/ModchipControl.h"
#include "xblast/modchip/UserBanks.h"
#include "xblast/settings/xblastSettings.h"
#include "xblast/settings/xblastSettingsChangeTracker.h"
#include "xblast/settings/xblastSettingsDefs.h"

#define HINT_TOP     (vmode.height - 54) // Above the version
#define LIST_TOP     (ICON_MENU_TOP + 44)
#define LIST_HEIGHT  (HINT_TOP - 4 - LIST_TOP)
#define CAPTION_GAP  12 // Next to the icon
#define SMALL_LETTER 16 // Height in pixels
#define LINE_HEIGHT  20 // Of the two next to an icon

// Opacity
#define NOT_SELECTED 0x30
#define SELECTED     0xff

static ICON*    firstIcon;
ICON*           selectedIcon;

ICON*           bank512KBIcon;
ICON*           bank256KBIcon;
ICON*           userBankIcons[USER_BANK_COUNT_MAX];
ICON*           fullTSOPBankIcon;
ICON*           splitTSOPBank0Icon;
ICON*           splitTSOPBank1Icon;
ICON*           advancedMenuIcon;

// Boots the selected icon once it's over
static bool     isCountingDown;
static uint32_t secondsLeft;

static char     shownNetworkStatus[20];

// NULL if there are none
static ICON*    getLastIcon(void) {
    ICON* icon = firstIcon;

    while (icon != NULL && icon->nextIcon != NULL) {
        icon = icon->nextIcon;
    }
    return icon;
}

// They are shown in the order they are added
static void addIcon(ICON* icon) {
    ICON* lastIcon     = getLastIcon();

    icon->previousIcon = lastIcon;
    icon->nextIcon     = NULL;
    if (lastIcon == NULL) {
        firstIcon = icon;
    } else {
        lastIcon->nextIcon = icon;
    }
}

// The name is the one from the settings, empty if there is none
static void addBankIcon(ICON* icon, const char* name) {
    icon->name = name[0] != '\0' ? name : NULL;
    addIcon(icon);
}

static void addUserBankIcons(void) {
    for (int i = 0; i < getUserBankCount(); i++) {
        const FlashBank bank = getUserBank(i)->bank;

        if (UserBanks_isInMenu(bank)) {
            userBankIcons[i]->name = UserBanks_getName(bank);
            addIcon(userBankIcons[i]);
        }
    }
}

static void addTSOPIcons(void) {
    if (isPureXBlast() && xblastSettings.OSsettings.TSOPcontrol) {
        addBankIcon(splitTSOPBank0Icon, xblastSettings.OSsettings.biosNameTSOPFullSplit0);
        addBankIcon(splitTSOPBank1Icon, xblastSettings.OSsettings.biosNameTSOPSplit1);
    } else {
        addBankIcon(fullTSOPBankIcon, xblastSettings.OSsettings.biosNameTSOPFullSplit0);
    }
}

// The settings and the banks can change while a menu is open, so this is done again each time the icons are drawn
static void listIcons(void) {
    firstIcon = NULL;

    if (TSOPRecoveryMode == false) { // Do not try to boot anything if in TSOP recovery.
        if (isXBlastCompatible()) {
            addBankIcon(bank512KBIcon, xblastSettings.OSsettings.biosName512Bank);
            addBankIcon(bank256KBIcon, xblastSettings.OSsettings.biosName256Bank);
        }
        addUserBankIcons();
        if (xblastSettings.OSsettings.TSOPhide == false) {
            addTSOPIcons();
        }
    }
    addIcon(advancedMenuIcon);
}

// The first one, but not the bank XBlast OS runs from. The menu is always in the list.
static ICON* getDefaultIcon(void) {
    ICON* icon = firstIcon;

    while (isUsedByOS(icon->bankID)) {
        icon = icon->nextIcon;
    }
    return icon;
}

// Selects the active bank at first, or the default icon if the selected one isn't in the list
static void checkSelectedIcon(void) {
    ICON* icon = firstIcon;

    if (selectedIcon == NULL) {
        while (icon != NULL && icon->bankID != xblastSettings.OSsettings.activeBank) {
            icon = icon->nextIcon;
        }
    } else {
        while (icon != NULL && icon != selectedIcon) {
            icon = icon->nextIcon;
        }
    }
    selectedIcon = icon != NULL ? icon : getDefaultIcon();
}

// Index of the first icon on the screen. The selected one is in the middle, except at both ends of the list.
static int getFirstVisible(int selected, int visibleCount, int count) {
    const int first = selected - visibleCount / 2;

    if (first < 0) {
        return 0;
    }
    return first > count - visibleCount ? count - visibleCount : first;
}

// The name of the BIOS, then its bank. Without a name, only the bank, in the middle.
static void drawIconText(const ICON* icon, int left, int top) {
    const char* bankName = getBankName(icon->bankID); // NULL for the menu

    textColor            = icon == selectedIcon ? getTheme()->text : getTheme()->dimText;
    textX                = left;
    textY                = top + (ICON_HEIGHT - SMALL_LETTER) / 2;
    if (icon->name == NULL) {
        printk("Boot %s", bankName);
    } else if (bankName == NULL) {
        printk("%s", icon->name);
    } else {
        textY = top + (ICON_HEIGHT - LINE_HEIGHT - SMALL_LETTER) / 2;
        printk("%s", icon->name);
        textColor = getTheme()->dimText;
        textX     = left;
        textY += LINE_HEIGHT;
        printk("%s", bankName);
    }
}

static void drawMenuIcon(const ICON* icon, int left, int top) {
    const bool isSelected = icon == selectedIcon;

    drawIcon(icon->picture, left, top, isSelected ? SELECTED : NOT_SELECTED);
    drawIconText(icon, left + ICON_WIDTH + CAPTION_GAP, top);
}

// From top to bottom, on the left. The scroll bar is on the right, as in the other menus.
static void drawIcons(void) {
    const int left  = vmode.xmargin + MAIN_MENU_MARGIN;
    int       count = 0, selected = 0;
    int       visibleCount = LIST_HEIGHT / ICON_HEIGHT;
    int       first, index = 0;

    for (const ICON* icon = firstIcon; icon != NULL; icon = icon->nextIcon) {
        if (icon == selectedIcon) {
            selected = count;
        }
        count++;
    }

    if (visibleCount > count) {
        visibleCount = count;
    }
    first = getFirstVisible(selected, visibleCount, count);

    drawScrollBar(vmode.width - left - SCROLL_BAR_WIDTH, LIST_TOP, visibleCount * ICON_HEIGHT, first, visibleCount, count);
    for (const ICON* icon = firstIcon; icon != NULL; icon = icon->nextIcon) {
        if (index >= first && index < first + visibleCount) {
            drawMenuIcon(icon, left, LIST_TOP + (index - first) * ICON_HEIGHT);
        }
        index++;
    }
}

static void drawFooter(void) {
    const uint8_t uncommittedChanges = countUncommittedChanges();
    char          changes[40]        = "";

    if (uncommittedChanges > 0) {
        sprintf(changes, "   Uncommitted changes: %u", uncommittedChanges);
    }
    strcpy(shownNetworkStatus, getNetworkStatus());
    textColor = getTheme()->dimText;
    centerScreenPrintk(vmode.height - 30, "v" VERSION GIT_HASH "%s%s%s", shownNetworkStatus[0] != '\0' ? "   " : "", shownNetworkStatus, changes);
}

static void showOnLCD(void) {
    char text[21];

    if (xLCD.enable == 0 || xblastSettings.LCDsettings.customTextBoot) {
        return;
    }
    WriteLCDLine(1, CENTERSTRING, getLCDBankName(selectedIcon->bankID));
    if (isCountingDown) {
        sprintf(text, "Auto boot in %us", secondsLeft);
        WriteLCDLine(2, CENTERSTRING, text);
    } else {
        WriteLCDClearLine(2);
    }
    WriteLCDClearLine(3);
}

// What stays on the LCD while the bank boots
static void showBootOnLCD(void) {
    if (xLCD.enable == 0) {
        return;
    }
    if (xblastSettings.LCDsettings.displayMsgBoot == 0) {
        WriteLCDCommand(DISP_CLEAR);
    } else if (xblastSettings.LCDsettings.customTextBoot == 0) {
        if (xblastSettings.LCDsettings.displayBIOSNameBoot) {
            WriteLCDLine(1, CENTERSTRING, getLCDBankName(selectedIcon->bankID));
        } else {
            WriteLCDClearLine(1);
        }
        WriteLCDClearLine(2); // Countdown
    }
    finishLCDText();
}

static void drawMenu(void) {
    restoreScreen();
    listIcons();
    checkSelectedIcon();

    drawFooter();
    drawIcons();
    textColor = getTheme()->text;
    if (isCountingDown) {
        centerScreenPrintk(ICON_MENU_TOP, "\2Please select from menu \2 (%u)", secondsLeft);
    } else {
        centerScreenPrintk(ICON_MENU_TOP, "\2Please select from menu \2");
    }
    if (selectedIcon != advancedMenuIcon) {
        textColor = getTheme()->dimText;
        centerScreenPrintk(HINT_TOP, "A: boot   X: boot in safe mode");
    }
    showOnLCD();
}

static bool isCountdownAllowed(void) {
    const uint8_t bank = xblastSettings.OSsettings.activeBank;

    if (xblastSettings.OSsettings.bootTimeout == 0 || isXBE() || bank == BNKOS) {
        return false;
    }
    if (isUsedByOS(bank)) { // It would start itself again and again
        return false;
    }
    // The bank was erased, it would boot another one
    if (findUserBank(bank) != NULL && UserBanks_isInMenu(bank) == false) {
        return false;
    }
    if (isTSOPBank(bank) && xblastSettings.OSsettings.TSOPhide) {
        return false;
    }
    return true;
}

// Safe mode is only for banks
static void openSelectedIcon(bool isSafeMode) {
    restoreScreen();
    // For what the bank script prints
    textLeftMargin = MAIN_MENU_MARGIN;
    textX          = vmode.xmargin + textLeftMargin;
    textY          = vmode.ymargin + 64;

    if (selectedIcon != advancedMenuIcon) {
        showBootOnLCD();
        smcSetSafeMode(isSafeMode);
    }
    selectedIcon->action(selectedIcon->actionData);
    smcSetSafeMode(false); // The bank couldn't be booted
}

void IconMenu(void) {
    const uint32_t countdownTime = xblastSettings.OSsettings.bootTimeout * 1000;
    const Theme*   shownTheme    = getTheme();
    uint32_t       startTime;

    saveScreen(); // Without the menu

    isCountingDown = isCountdownAllowed();
    secondsLeft    = xblastSettings.OSsettings.bootTimeout;
    drawMenu();
    startTime = getMS();

    while (true) {
        bool isChanged = false, isOpened = false, isSafeMode = false;

        runBackgroundTasks();
        if (isCountingDown == false) { // Otherwise a bank is about to boot
            updateNetwork();
        }
        if (strcmp(shownNetworkStatus, getNetworkStatus()) != 0) {
            isChanged = true;
        }

        // They go around at the ends of the list, and stop the countdown
        if (isDownPressed()) {
            selectedIcon   = selectedIcon->nextIcon != NULL ? selectedIcon->nextIcon : firstIcon;
            isCountingDown = false;
            isChanged      = true;
        } else if (isUpPressed()) {
            selectedIcon   = selectedIcon->previousIcon != NULL ? selectedIcon->previousIcon : getLastIcon();
            isCountingDown = false;
            isChanged      = true;
        }
        if (isAcceptPressed()) {
            isOpened = true;
        } else if (isXPressed() && selectedIcon != advancedMenuIcon) {
            isOpened   = true;
            isSafeMode = true;
        }

        if (isCountingDown) {
            const uint32_t elapsed = getMS() - startTime;

            keepScreenOn();
            if (elapsed >= countdownTime) {
                isOpened = true;
            } else {
                const uint32_t newSecondsLeft = (countdownTime - elapsed + 999) / 1000; // Rounded up

                isChanged                     = isChanged || newSecondsLeft != secondsLeft;
                secondsLeft                   = newSecondsLeft;
            }
        }

        if (isOpened) {
            isCountingDown = false;
            openSelectedIcon(isSafeMode); // Only returns from the menu, or if the bank couldn't be booted
            if (getTheme() != shownTheme) {
                shownTheme = getTheme();
                printMainMenuHeader();
                saveScreen();
            }
            isChanged = true;
        }
        if (isChanged) {
            drawMenu();
        }
    }
}
