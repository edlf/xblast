/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#include "TextMenu.h"
#include "BootEEPROM.h"
#include "BootVideo.h"
#include "MenuActions.h"
#include "config.h"
#include "drivers/usb/sys/xpad.h"
#include "lib/cromwell/cromString.h"
#include "lib/cromwell/cromSystem.h"
#include "lib/time/timeManagement.h"
#include "memory_layout.h"
#include "string.h"
#include "video.h"
#include "xblast/modchip/BootLCD.h"
#include "xblast/settings/xblastSettingsChangeTracker.h"
#include "xblast/settings/xblastSettingsDefs.h"
#include <stdlib.h>

static void         textMenuLCDPrint(TEXTMENU *menu, TEXTMENUITEM *selectedItem);

int                 breakOutOfMenu = 0;
static unsigned int temp, oldTemp;
static int          timeRemain    = 0;
static int          oldTimeRemain = 0;
static int          visibleCount  = 0;

static void         TextMenuDraw(TEXTMENU *menu, TEXTMENUITEM *firstVisibleMenuItem, TEXTMENUITEM *selectedItem);

static void         TextMenuAddItem(TEXTMENU *menu, TEXTMENUITEM *newMenuItem) {
    TEXTMENUITEM *menuItem        = menu->firstMenuItem;
    TEXTMENUITEM *currentMenuItem = NULL;

    while (menuItem != NULL) {
        currentMenuItem = menuItem;
        menuItem        = menuItem->nextMenuItem;
    }

    if (currentMenuItem == NULL) {
        // This is the first icon in the chain
        menu->firstMenuItem = newMenuItem;
    }
    // Append to the end of the chain
    else {
        currentMenuItem->nextMenuItem = newMenuItem;
    }
    newMenuItem->nextMenuItem     = NULL;
    newMenuItem->previousMenuItem = currentMenuItem;
}

TEXTMENU *newTextMenu(const char *caption) {
    TEXTMENU *menu = calloc(1, sizeof(TEXTMENU));

    strncpy(menu->szCaption, caption, MENUCAPTIONSIZE);
    return menu;
}

TEXTMENUITEM *addMenuItem(TEXTMENU *menu, const char *caption, void (*function)(void *), void *data) {
    TEXTMENUITEM *item = calloc(1, sizeof(TEXTMENUITEM));

    strncpy(item->szCaption, caption, MENUCAPTIONSIZE);
    item->functionPtr     = function;
    item->functionDataPtr = data;
    TextMenuAddItem(menu, item);
    item->nextAllocatedItem  = menu->firstAllocatedItem;
    menu->firstAllocatedItem = item;
    return item;
}

TEXTMENUITEM *addChildMenu(TEXTMENU *menu, const char *caption, TEXTMENU *childMenu) {
    TEXTMENUITEM *item = addMenuItem(menu, caption, DrawChildTextMenu, childMenu);

    item->childMenu    = childMenu;
    return item;
}

TEXTMENUITEM *addMenuItemWithValue(TEXTMENU *menu, const char *caption, void (*function)(void *), int value) {
    int          *data = malloc(sizeof(int));
    TEXTMENUITEM *item = addMenuItem(menu, caption, function, data);

    *data              = value;
    item->dataPtrAlloc = true;
    return item;
}

TEXTMENUITEM *addMenuSetting(TEXTMENU *menu, const char *caption, const char *value, void (*select)(void *), void (*left)(void *), void (*right)(void *)) {
    TEXTMENUITEM *item = addMenuItem(menu, caption, select, NULL);

    strncpy(item->szParameter, value, MENUCAPTIONSIZE);
    if (select != NULL) {
        item->functionDataPtr = item->szParameter;
    }
    if (left != NULL) {
        item->functionLeftPtr     = left;
        item->functionLeftDataPtr = item->szParameter;
    }
    if (right != NULL) {
        item->functionRightPtr     = right;
        item->functionRightDataPtr = item->szParameter;
    }
    return item;
}

TEXTMENUITEM *addMenuSlider(TEXTMENU *menu, const char *caption, const char *value, void (*left)(void *), void (*right)(void *)) {
    TEXTMENUITEM *item      = addMenuSetting(menu, caption, value, NULL, left, right);

    item->functionLTPtr     = left;
    item->functionLTDataPtr = item->szParameter;
    item->functionRTPtr     = right;
    item->functionRTDataPtr = item->szParameter;
    return item;
}

static const char *getYesNoText(bool enabled) {
    return enabled ? "Yes" : "No";
}

void setMenuToggleText(void *itemStr, bool enabled) {
    strcpy(itemStr, getYesNoText(enabled));
}

TEXTMENUITEM *addMenuToggle(TEXTMENU *menu, const char *caption, bool enabled, void (*toggle)(void *)) {
    return addMenuSetting(menu, caption, getYesNoText(enabled), toggle, toggle, toggle);
}

#define FITTING_CAPTION_MAX 256

static bool fitsScreen(const char *caption, unsigned int maxWidth) {
    char wide[MENUCAPTIONSIZE + 2] = "\2"; // Menus are drawn with big characters

    if (strlen(caption) > MENUCAPTIONSIZE) {
        return false;
    }
    strcpy(&wide[1], caption);
    return BootVideoGetStringTotalWidth(wide) <= maxWidth;
}

void setFittingCaption(char *caption, const char *text, unsigned int indent) {
    const unsigned int maxWidth = vmode.width - 2 * vmode.xmargin - indent;
    char               clean[FITTING_CAPTION_MAX], shortened[FITTING_CAPTION_MAX + 4];
    unsigned int       length;

    for (length = 0; text[length] != '\0' && length < sizeof(clean) - 1; length++) {
        clean[length] = (text[length] < ' ' || text[length] > '~') ? '?' : text[length];
    }
    clean[length] = '\0';
    strcpy(shortened, clean);

    for (unsigned int kept = length; kept > 2 && fitsScreen(shortened, maxWidth) == false; kept--) {
        const unsigned int tail = (kept - 1) / 2;
        const unsigned int head = kept - 1 - tail;
        memcpy(shortened, clean, head);
        memcpy(&shortened[head], "...", 3);
        strcpy(&shortened[head + 3], &clean[length - tail]);
    }
    strncpy(caption, shortened, MENUCAPTIONSIZE); // Already zeroed
}

// Draw one line of a table, text gets split at each tab
static void drawTableRow(const TEXTMENU *menu, const char *text) {
    const unsigned int posY = VIDEO_CURSOR_POSY;

    for (unsigned int i = 0; i < menu->columnCount; i++) {
        char               cell[MENUCAPTIONSIZE + 1];
        unsigned int       length = 0;
        const unsigned int left   = (vmode.width - menu->tableWidth) / 2 + menu->columns[i].x;

        while (*text != '\0' && *text != '\t') {
            if (length < MENUCAPTIONSIZE) {
                cell[length++] = *text;
            }
            text++;
        }
        cell[length]      = '\0';

        VIDEO_CURSOR_POSX = (left - (menu->columns[i].rightAligned ? BootVideoGetStringTotalWidth(cell) : 0)) << 2;
        VIDEO_CURSOR_POSY = posY;
        printk("%s", cell);

        if (*text == '\0') {
            break;
        }
        text++; // Skip the tab
    }

    VIDEO_CURSOR_POSX = vmode.xmargin << 2;
    VIDEO_CURSOR_POSY = posY + 16;
}

// Column titles with a line under them
static void drawTableHeader(const TEXTMENU *menu) {
    unsigned int      *fb   = (unsigned int *)FB_START;
    const unsigned int left = (vmode.width - menu->tableWidth) / 2;

    VIDEO_ATTR              = 0xffc8c8c8;
    drawTableRow(menu, menu->columnTitles);

    // 2 lines thick so it doesn't flicker on interlaced TVs
    for (unsigned int y = VIDEO_CURSOR_POSY; y < VIDEO_CURSOR_POSY + 2; y++) {
        for (unsigned int x = left; x < left + menu->tableWidth; x++) {
            fb[y * vmode.width + x] = 0xffc8c8c8;
        }
    }
    VIDEO_CURSOR_POSY += 4;
}

static void TextMenuDraw(TEXTMENU *menu, TEXTMENUITEM *firstVisibleMenuItem, TEXTMENUITEM *selectedItem) {
    TEXTMENUITEM *item = NULL;
    int           menucount;

    VIDEO_CURSOR_POSX = 19 << 2; // In bytes, must be a multiple of 4 or colours get shifted
    VIDEO_CURSOR_POSY = 45;

    // Draw the menu title.
    VIDEO_ATTR        = 0xff00ff;

    printk("\2          %s\n\2", menu->szCaption);

    if (temp != 0) {
        // If we have a timeout running...
        printk("  (%i)\2", timeRemain);
    }

    VIDEO_CURSOR_POSY += 20;

    // Draw the menu items

    // If we were moving up, the

    item         = firstVisibleMenuItem;

    visibleCount = menu->visibleCount;

    if (visibleCount == 0) {
        visibleCount = 10;
    }

    if (menu->columns != NULL) {
        drawTableHeader(menu);
    }

    for (menucount = 0; menucount < visibleCount; menucount++) {
        if (item == NULL) {
            // No more menu items to draw
            break;
        }
        // Selected item in yellow, or orange if it's a warning so that it still stands out
        if (item == selectedItem) {
            VIDEO_ATTR = item->isWarning ? 0xff9f00 : 0xffef37;
        } else if (item->isWarning) {
            VIDEO_ATTR = 0xffff1515;
        }
        // If noSelect flag, draw in red.
        else if (item->noSelect == NOSELECTERROR) {
            VIDEO_ATTR = 0xffff1515;
        } else {
            VIDEO_ATTR = 0xffffff;
        }
        // Font size 2=big.
        if (menu->columns != NULL) {
            char row[2 * MENUCAPTIONSIZE + 1];
            sprintf(row, "%s%s", item->szCaption, item->szParameter);
            drawTableRow(menu, row);
        } else if (menu->smallChars) {
            printk("               %s%s\n", item->szCaption, item->szParameter);
        } else {
            printk("\2               %s%s\n", item->szCaption, item->szParameter);
        }
        item = item->nextMenuItem;
    }

    if (menu->hideUncommittedChangesLabel == false) {
        unsigned char uncommittedChanges = LPCMod_CountNumberOfChangesInSettings(false, NULL);
        uncommittedChanges += generateEEPROMChangeList(false, NULL); // do not generate strings
        if (LPCMod_checkForBootScriptChanges()) {
            uncommittedChanges += 1;
        }

        if (LPCMod_checkForBackupEEPROMChange()) {
            uncommittedChanges += 1;
        }

        if (uncommittedChanges > 0) {
            // There are settings that have changed.
            VIDEO_CURSOR_POSY = vmode.height - 30;
            VIDEO_CURSOR_POSX = vmode.width - 480;
            VIDEO_ATTR        = 0x88c8c8c8;
            printk("Uncommitted changes: %u", uncommittedChanges);
        }
    }

    textMenuLCDPrint(menu, selectedItem);
}

void TextMenu(TEXTMENU *menu, TEXTMENUITEM *selectedItem) {
    if (menu->firstMenuItem == NULL) { // Nothing to show or select
        breakOutOfMenu = 0;
        return;
    }

    temp = menu->timeout;
    unsigned int COUNT_start;
    COUNT_start = getMS();

    TEXTMENUITEM *selectedMenuItem, *firstVisibleMenuItem;
    BootVideoClearScreen(&jpegBackdrop, 0, 0xffff);

    if (selectedItem != NULL)
        selectedMenuItem = selectedItem;
    else
        selectedMenuItem = menu->firstMenuItem;

    firstVisibleMenuItem = menu->firstMenuItem;
    TextMenuDraw(menu, firstVisibleMenuItem, selectedMenuItem);

    repeat_xpad_stop();

    // Main menu event loop.
    while (cromwellLoop()) {
        if (repeat_xpad_BUTTON(TRIGGER_XPAD_PAD_UP) == 1) {
            oldTemp = temp;
            temp    = 0;
            if (oldTemp != 0) {
                BootVideoClearScreen(&jpegBackdrop, 0, 0xffff);
            }

            if (selectedMenuItem->previousMenuItem != NULL) {
                if (firstVisibleMenuItem == selectedMenuItem) {
                    firstVisibleMenuItem = selectedMenuItem->previousMenuItem;
                    BootVideoClearScreen(&jpegBackdrop, 0, 0xffff);
                }
                selectedMenuItem = selectedMenuItem->previousMenuItem;
                TextMenuDraw(menu, firstVisibleMenuItem, selectedMenuItem);
            }
        } else if (repeat_xpad_BUTTON(TRIGGER_XPAD_PAD_DOWN) == 1) {
            oldTemp = temp;
            temp    = 0;
            if (oldTemp != 0) {
                BootVideoClearScreen(&jpegBackdrop, 0, 0xffff);
            }

            int i = 0;
            if (selectedMenuItem->nextMenuItem != NULL) {
                if (selectedMenuItem->nextMenuItem->noSelect == 0) // Do not select items with noSelect flag
                {
                    TEXTMENUITEM *lastVisibleMenuItem = firstVisibleMenuItem;
                    // 8 menu items per page.
                    for (i = 0; i < visibleCount - 1; i++) {
                        if (lastVisibleMenuItem->nextMenuItem == NULL) {
                            break;
                        }
                        lastVisibleMenuItem = lastVisibleMenuItem->nextMenuItem;
                    }
                    if (selectedMenuItem == lastVisibleMenuItem) {
                        firstVisibleMenuItem = firstVisibleMenuItem->nextMenuItem;
                        BootVideoClearScreen(&jpegBackdrop, 0, 0xffff);
                    }
                    selectedMenuItem = selectedMenuItem->nextMenuItem;
                    TextMenuDraw(menu, firstVisibleMenuItem, selectedMenuItem);
                }
            }
        } else if (risefall_xpad_BUTTON(TRIGGER_XPAD_KEY_A) == 1 ||
                   risefall_xpad_STATE(XPAD_STATE_START) == 1 ||
                   (unsigned int)temp > (0x369E99 * MENU_TIMEWAIT)) {
            temp = 0;
            BootVideoClearScreen(&jpegBackdrop, 0, 0xffff);
            VIDEO_ATTR = 0xffffff;
            // Menu item selected - invoke function pointer.

            if (selectedMenuItem->functionPtr != NULL) {
                BootVideoClearScreen(&jpegBackdrop, 0, 0xffff);
                VIDEO_ATTR = 0xffffff;
                selectedMenuItem->functionPtr(selectedMenuItem->functionDataPtr);
                repeat_xpad_stop();
            }
            // Clear the screen again
            BootVideoClearScreen(&jpegBackdrop, 0, 0xffff);
            VIDEO_ATTR = 0xffffff;
            // Did the function that was run set the 'Quit the menu' flag?
            if (breakOutOfMenu) {
                breakOutOfMenu = 0;
                return;
            }
            // We need to redraw ourselves
            TextMenuDraw(menu, firstVisibleMenuItem, selectedMenuItem);
        } else if (risefall_xpad_BUTTON(TRIGGER_XPAD_PAD_LEFT) == 1) {
            oldTemp = temp;
            temp    = 0;
            if (oldTemp != 0) {
                BootVideoClearScreen(&jpegBackdrop, 0, 0xffff);
            }

            VIDEO_ATTR = 0xffffff;
            // Menu item selected - invoke function pointer.
            if (selectedMenuItem->functionLeftPtr != NULL) {
                selectedMenuItem->functionLeftPtr(selectedMenuItem->functionLeftDataPtr);
                // Clear the screen again
                BootVideoClearScreen(&jpegBackdrop, 0, 0xffff);
                VIDEO_ATTR = 0xffffff;
                // Did the function that was run set the 'Quit the menu' flag?
                if (breakOutOfMenu) {
                    breakOutOfMenu = 0;
                    return;
                }
            }
            // We need to redraw ourselves
            TextMenuDraw(menu, firstVisibleMenuItem, selectedMenuItem);
        } else if (risefall_xpad_BUTTON(TRIGGER_XPAD_PAD_RIGHT) == 1) {
            oldTemp = temp;
            temp    = 0;
            if (oldTemp != 0) {
                BootVideoClearScreen(&jpegBackdrop, 0, 0xffff);
            }

            VIDEO_ATTR = 0xffffff;
            // Menu item selected - invoke function pointer.
            if (selectedMenuItem->functionRightPtr != NULL) {
                selectedMenuItem->functionRightPtr(selectedMenuItem->functionRightDataPtr);
                // Clear the screen again
                BootVideoClearScreen(&jpegBackdrop, 0, 0xffff);
                VIDEO_ATTR = 0xffffff;
                // Did the function that was run set the 'Quit the menu' flag?
                if (breakOutOfMenu) {
                    breakOutOfMenu = 0;
                    return;
                }
            }
            // We need to redraw ourselves
            TextMenuDraw(menu, firstVisibleMenuItem, selectedMenuItem);
        } else if (risefall_xpad_BUTTON(TRIGGER_XPAD_TRIGGER_RIGHT) == 1) {
            wait_ms(50);
            oldTemp = temp;
            temp    = 0;
            if (oldTemp != 0) {
                BootVideoClearScreen(&jpegBackdrop, 0, 0xffff);
            }

            VIDEO_ATTR = 0xffffff;
            // Menu item selected - invoke function pointer.
            if (selectedMenuItem->functionRTPtr != NULL) {
                selectedMenuItem->functionRTPtr(selectedMenuItem->functionRTDataPtr);
                // Clear the screen again
                BootVideoClearScreen(&jpegBackdrop, 0, 0xffff);
                VIDEO_ATTR = 0xffffff;
                // Did the function that was run set the 'Quit the menu' flag?
                if (breakOutOfMenu) {
                    breakOutOfMenu = 0;
                    return;
                }
            }
            // We need to redraw ourselves
            TextMenuDraw(menu, firstVisibleMenuItem, selectedMenuItem);
        } else if (risefall_xpad_BUTTON(TRIGGER_XPAD_TRIGGER_LEFT) == 1) {
            wait_ms(50);
            oldTemp = temp;
            temp    = 0;
            if (oldTemp != 0) {
                BootVideoClearScreen(&jpegBackdrop, 0, 0xffff);
            }

            VIDEO_ATTR = 0xffffff;
            // Menu item selected - invoke function pointer.
            if (selectedMenuItem->functionLTPtr != NULL) {
                selectedMenuItem->functionLTPtr(selectedMenuItem->functionLTDataPtr);
                // Clear the screen again
                BootVideoClearScreen(&jpegBackdrop, 0, 0xffff);
                VIDEO_ATTR = 0xffffff;
                // Did the function that was run set the 'Quit the menu' flag?
                if (breakOutOfMenu) {
                    breakOutOfMenu = 0;
                    return;
                }
            }
            // We need to redraw ourselves
            TextMenuDraw(menu, firstVisibleMenuItem, selectedMenuItem);
        }

        else if (risefall_xpad_BUTTON(TRIGGER_XPAD_KEY_B) == 1 ||
                 risefall_xpad_STATE(XPAD_STATE_BACK) == 1) {
            BootVideoClearScreen(&jpegBackdrop, 0, 0xffff);
            VIDEO_ATTR             = 0xffffff;
            temp                   = 0;
            bypassConfirmDialog[0] = 0; // reset for confirmDialog
            return;
        }

        if (temp != 0) {
            temp          = getMS() - COUNT_start;
            oldTimeRemain = timeRemain;
            timeRemain    = MENU_TIMEWAIT - temp / 1000;
            if (oldTimeRemain != timeRemain) {
                BootVideoClearScreen(&jpegBackdrop, 0, 0xffff);
                TextMenuDraw(menu, firstVisibleMenuItem, selectedMenuItem);
            }
        }
    }
}

static void textMenuLCDPrint(TEXTMENU *menu, TEXTMENUITEM *selectedItem) {
    int  i;
    char titleLine[xLCD.LineSize + 1];

    if (xLCD.enable == 1) {
        if (LPCmodSettings.LCDsettings.customTextBoot == 0) {
            bool colon = false;
            xLCD.PrintLine(1, JUSTIFYLEFT, menu->szCaption);
            titleLine[xLCD.LineSize] = 0;           // End of line character.
            memset(titleLine, 0x20, xLCD.LineSize); // Fill with "Space" characters.
            for (i = 0; i < strlen(selectedItem->szCaption); i++) {
                if (selectedItem->szCaption[i] == ':' && i >= 7) // Quick fix to display F: and G: drive strings in their entirety
                {                                                // as they would be cut off by this logic on the LCD.
                    if (i < xLCD.LineSize)                       // Copy characters as long as we're under 20 characters or no ':' was encountered.
                    {
                        titleLine[i] = selectedItem->szCaption[i];
                    }
                    colon = true;
                    break; // Leave the for-loop as no other character will be printed on this line.
                } else {
                    if (i < xLCD.LineSize) {
                        titleLine[i] = selectedItem->szCaption[i] == '\t' ? ' ' : selectedItem->szCaption[i]; // Print out the ':' character anyway.
                    }
                }
            }
            if (LPCmodSettings.LCDsettings.nbLines >= 4) {
                xLCD.PrintLine(2, JUSTIFYLEFT, titleLine);
                if (colon) {
                    int length = strlen(selectedItem->szParameter);

                    if (length > xLCD.LineSize) {
                        length = xLCD.LineSize;
                    }
                    memset(titleLine, 0x20, xLCD.LineSize);                                        // Fill with "Space" characters.
                    memcpy(&titleLine[xLCD.LineSize - length], selectedItem->szParameter, length); // Justify text to the right of the screen.
                    xLCD.PrintLine(3, JUSTIFYLEFT, titleLine);
                    colon = false;
                } else {
                    xLCD.ClearLine(3);
                }
            } else if (LPCmodSettings.LCDsettings.nbLines == 2) {
                xLCD.PrintLine(1, JUSTIFYLEFT, titleLine); // Show current highlighted menu entry on 2 lines LCD.
            }
        }
    }
}
