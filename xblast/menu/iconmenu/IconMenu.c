// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * Redesigned icon menu, allowing icons to be added/removed at runtime.
 * 02/10/04 - David Pye dmp@davidmpye.dyndns.org
 *
 * The icons are made in IconMenuInit.c, and listIcons() chooses the ones that are shown.
 */

#include "IconMenu.h"
#include "BootVideo.h"
#include "config.h"
#include "drivers/usb/sys/xpad.h"
#include "gitHash.h"
#include "lib/cromwell/cromString.h"
#include "lib/cromwell/cromSystem.h"
#include "lib/time/timeManagement.h"
#include "memory_layout.h"
#include "string.h"
#include "video.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/modchip/BootLCD.h"
#include "xblast/modchip/BootLPCMod.h"
#include "xblast/modchip/XeniumBanks.h"
#include "xblast/settings/xblastSettings.h"
#include "xblast/settings/xblastSettingsChangeTracker.h"
#include "xblast/settings/xblastSettingsDefs.h"

#define VISIBLE_ICONS  3
#define ICON_DISTANCE  140
#define ARROW_DISTANCE 230 // From the middle of the screen

// Opacity
#define NOT_SELECTED 0x30
#define SELECTED     0xff

extern int      nTempCursorMbrX, nTempCursorMbrY;

static ICON*    firstIcon;
ICON*           selectedIcon;

ICON*           icon512BankIcon;
ICON*           icon256BankIcon;
ICON*           iconXeniumBankIcons[XENIUM_BANK_COUNT];
ICON*           iconFullTSOPBankIcon;
ICON*           iconSplitTSOPBank0Icon;
ICON*           iconSplitTSOPBank1Icon;
ICON*           advancedMenuIcon;

// Boots the selected icon once it's over
static bool     isCountingDown;
static uint32_t secondsLeft;

// They are shown in the order they are added
static void     addIcon(ICON* icon) {
    ICON* lastIcon     = firstIcon;

    icon->previousIcon = NULL;
    icon->nextIcon     = NULL;
    if (firstIcon == NULL) {
        firstIcon = icon;
        return;
    }

    while (lastIcon->nextIcon != NULL) {
        lastIcon = lastIcon->nextIcon;
    }
    lastIcon->nextIcon = icon;
    icon->previousIcon = lastIcon;
}

// The name is the one from the settings, empty if there is none
static void addBankIcon(ICON* icon, const char* name, const char* defaultCaption) {
    icon->szCaption = name[0] != '\0' ? name : defaultCaption;
    addIcon(icon);
}

static void addXeniumIcons(void) {
    static char captions[XENIUM_BANK_COUNT][50];

    for (int i = 0; i < XENIUM_BANK_COUNT; i++) {
        const XeniumBank* bank = &xeniumBanks[i];
        const char*       name = XeniumBanks_getName(bank->bank);

        if (XeniumBanks_isInMenu(bank->bank)) {
            if (name != NULL) {
                sprintf(captions[i], "%s (%s)", name, bank->name);
            } else {
                sprintf(captions[i], "Boot %s", bank->name);
            }
            iconXeniumBankIcons[i]->szCaption = captions[i];
            addIcon(iconXeniumBankIcons[i]);
        }
    }
}

static void addTSOPIcons(void) {
    if (isPureXBlast() && LPCmodSettings.OSsettings.TSOPcontrol) {
        addBankIcon(iconSplitTSOPBank0Icon, LPCmodSettings.OSsettings.biosNameTSOPFullSplit0, "Boot OnBoard Bank0");
        addBankIcon(iconSplitTSOPBank1Icon, LPCmodSettings.OSsettings.biosNameTSOPSplit1, "Boot OnBoard Bank1");
    } else {
        addBankIcon(iconFullTSOPBankIcon, LPCmodSettings.OSsettings.biosNameTSOPFullSplit0, "Boot OnBoard BIOS");
    }
}

// The settings and the banks can change while a menu is open, so this is done again each time the icons are drawn
static void listIcons(void) {
    firstIcon = NULL;

    if (TSOPRecoveryMode == false) { // Do not try to boot anything if in TSOP recovery.
        if (isXBlastCompatible()) {
            addBankIcon(icon512BankIcon, LPCmodSettings.OSsettings.biosName512Bank, "Boot 512KB bank");
            addBankIcon(icon256BankIcon, LPCmodSettings.OSsettings.biosName256Bank, "Boot 256KB bank");
        }
        if (isXenium()) {
            addXeniumIcons();
        }
        if (LPCmodSettings.OSsettings.TSOPhide == false) {
            addTSOPIcons();
        }
    }
    addIcon(advancedMenuIcon);
}

// Selects the active bank at first. If the selected icon isn't in the list, it's the first one.
static void checkSelectedIcon(void) {
    ICON* icon = firstIcon;

    if (selectedIcon == NULL) {
        while (icon != NULL && icon->bankID != LPCmodSettings.OSsettings.activeBank) {
            icon = icon->nextIcon;
        }
    } else {
        while (icon != NULL && icon != selectedIcon) {
            icon = icon->nextIcon;
        }
    }
    selectedIcon = icon != NULL ? icon : firstIcon;
}

// The selected icon is in the middle, except for the first and the last one of the list
static const ICON* getFirstVisibleIcon(void) {
    const ICON* icon = selectedIcon;

    if (icon->previousIcon != NULL) {
        icon = icon->previousIcon;
    }
    if (selectedIcon->nextIcon == NULL && icon->previousIcon != NULL) {
        icon = icon->previousIcon;
    }
    return icon;
}

static void drawIcon(IconPicture picture, int center, int top, uint8_t opacity) {
    BootVideoDrawIcon(picture, center - ICON_WIDTH / 2, top, opacity);
}

static void drawIcons(void) {
    const int   top          = vmode.height - 154;
    const int   middle       = vmode.width / 2;
    const ICON* firstVisible = getFirstVisibleIcon();
    const ICON* icon         = firstVisible;
    int         count        = 0, center;

    while (icon != NULL && count < VISIBLE_ICONS) {
        icon = icon->nextIcon;
        count++;
    }
    if (firstVisible->previousIcon != NULL) {
        drawIcon(ICON_LEFT_ARROW, middle - ARROW_DISTANCE, top, SELECTED);
    }
    if (icon != NULL) {
        drawIcon(ICON_RIGHT_ARROW, middle + ARROW_DISTANCE, top, SELECTED);
    }

    icon   = firstVisible;
    center = middle - (count - 1) * ICON_DISTANCE / 2;
    for (int i = 0; i < count; i++) {
        if (icon == selectedIcon) {
            VIDEO_ATTR = COLOR_WHITE;
            centerPrintK(center, vmode.height - 60, "%s", icon->szCaption);
        }
        drawIcon(icon->picture, center, top, icon == selectedIcon ? SELECTED : NOT_SELECTED);
        icon = icon->nextIcon;
        center += ICON_DISTANCE;
    }
}

static void drawFooter(void) {
    const uint8_t uncommittedChanges = countUncommittedChanges();

    VIDEO_ATTR                       = COLOR_GRAY;
    if (uncommittedChanges > 0) {
        centerScreenPrintk(vmode.height - 30, "v" VERSION GIT_HASH "   Uncommitted changes: %u", uncommittedChanges);
    } else {
        centerScreenPrintk(vmode.height - 30, "v" VERSION GIT_HASH);
    }
}

static void showOnLCD(void) {
    char text[21];

    if (xLCD.enable == 0 || LPCmodSettings.LCDsettings.customTextBoot) {
        return;
    }
    WriteLCDLine(1, CENTERSTRING, LPCMod_LCDBankString(selectedIcon->bankID));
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
    if (LPCmodSettings.LCDsettings.displayMsgBoot == 0) {
        WriteLCDCommand(DISP_CLEAR);
    } else if (LPCmodSettings.LCDsettings.customTextBoot == 0) {
        if (LPCmodSettings.LCDsettings.displayBIOSNameBoot) {
            WriteLCDLine(1, CENTERSTRING, LPCMod_LCDBankString(selectedIcon->bankID));
        } else {
            WriteLCDClearLine(1);
        }
        WriteLCDClearLine(2); // Countdown
    }
}

// Back to what was there before the menu was drawn.
// TODO: this still has the old background color if it was changed in the menu.
static void restoreScreen(void) {
    memcpy((void*)FB_START, videosavepage, FB_SIZE);
}

static void drawMenu(void) {
    restoreScreen();
    listIcons();
    checkSelectedIcon();

    drawFooter();
    drawIcons();
    VIDEO_ATTR = COLOR_WHITE;
    if (isCountingDown) {
        centerScreenPrintk(vmode.height - 250, "\2Please select from menu \2 (%u)", secondsLeft);
    } else {
        centerScreenPrintk(vmode.height - 250, "\2Please select from menu \2");
    }
    showOnLCD();
}

static bool isTSOPBank(uint8_t bank) {
    return bank == BNKFULLTSOP || bank == BNKTSOPSPLIT0 || bank == BNKTSOPSPLIT1;
}

static bool isCountdownAllowed(void) {
    const uint8_t bank = LPCmodSettings.OSsettings.activeBank;

    if (LPCmodSettings.OSsettings.bootTimeout == 0 || isXBE() || bank == BNKOS) {
        return false;
    }
    // The bank was erased, it would boot another one
    if (getXeniumBank(bank) != NULL && XeniumBanks_isInMenu(bank) == false) {
        return false;
    }
    if (isTSOPBank(bank) && LPCmodSettings.OSsettings.TSOPhide) {
        return false;
    }
    return true;
}

static void openSelectedIcon(void) {
    restoreScreen();
    VIDEO_LEFT_MARGIN = MAIN_MENU_MARGIN;
    VIDEO_CURSOR_POSX = nTempCursorMbrX;
    VIDEO_CURSOR_POSY = nTempCursorMbrY;

    if (selectedIcon != advancedMenuIcon) {
        showBootOnLCD();
    }
    selectedIcon->functionPtr(selectedIcon->functionDataPtr);
}

bool IconMenu(void) {
    const uint32_t countdownTime = LPCmodSettings.OSsettings.bootTimeout * 1000;
    uint32_t       startTime;

    memcpy(videosavepage, (void*)FB_START, FB_SIZE);

    isCountingDown = isCountdownAllowed();
    secondsLeft    = LPCmodSettings.OSsettings.bootTimeout;
    drawMenu();
    startTime = getMS();

    while (cromwellLoop()) {
        bool isChanged = false, isOpened = false;

        // Left and right stop the countdown, even at the end of the list
        if (risefall_xpad_BUTTON(TRIGGER_XPAD_PAD_RIGHT) == 1) {
            if (selectedIcon->nextIcon != NULL) {
                selectedIcon = selectedIcon->nextIcon;
            }
            isCountingDown = false;
            isChanged      = true;
        } else if (risefall_xpad_BUTTON(TRIGGER_XPAD_PAD_LEFT) == 1) {
            if (selectedIcon->previousIcon != NULL) {
                selectedIcon = selectedIcon->previousIcon;
            }
            isCountingDown = false;
            isChanged      = true;
        }
        if (risefall_xpad_BUTTON(TRIGGER_XPAD_KEY_A) == 1 || risefall_xpad_STATE(XPAD_STATE_START) == 1) {
            isOpened = true;
        }

        if (isCountingDown) {
            const uint32_t elapsed = getMS() - startTime;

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
            openSelectedIcon(); // Only returns from the menu, or if the bank couldn't be booted
            isChanged = true;
        }
        if (isChanged) {
            drawMenu();
        }
    }
    return true; // BootResetAction() would open it again
}
