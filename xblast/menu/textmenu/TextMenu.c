// SPDX-License-Identifier: GPL-2.0-or-later

#include "TextMenu.h"
#include "BootVideo.h"
#include "MenuActions.h"
#include "drivers/usb/sys/xpad.h"
#include "lib/cromwell/cromString.h"
#include "lib/cromwell/cromSystem.h"
#include "lib/time/timeManagement.h"
#include "misc/ConfirmDialog.h"
#include "misc/ScrollBar.h"
#include "string.h"
#include "video.h"
#include "xblast/modchip/BootLCD.h"
#include "xblast/settings/xblastSettingsChangeTracker.h"
#include "xblast/settings/xblastSettingsDefs.h"
#include <stdlib.h>

#define DEFAULT_VISIBLE_COUNT 10

// In pixels
#define TITLE_TOP     45
#define TITLE_HEIGHT  52 // With the space under it
#define BOTTOM_MARGIN 63 // Has the number of uncommitted changes
#define LINE_HEIGHT   32 // Of big characters

int         breakOutOfMenu = 0;

static void TextMenuAddItem(TEXTMENU* menu, TEXTMENUITEM* newMenuItem) {
    TEXTMENUITEM* last = menu->firstMenuItem;

    while (last != NULL && last->nextMenuItem != NULL) {
        last = last->nextMenuItem;
    }

    if (last == NULL) {
        menu->firstMenuItem = newMenuItem;
    } else {
        last->nextMenuItem = newMenuItem;
    }
    newMenuItem->nextMenuItem     = NULL;
    newMenuItem->previousMenuItem = last;
}

TEXTMENU* newTextMenu(const char* caption) {
    TEXTMENU* menu = calloc(1, sizeof(TEXTMENU));

    strncpy(menu->szCaption, caption, MENUCAPTIONSIZE);
    return menu;
}

TEXTMENUITEM* addMenuItem(TEXTMENU* menu, const char* caption, void (*function)(void*), void* data) {
    TEXTMENUITEM* item = calloc(1, sizeof(TEXTMENUITEM));

    strncpy(item->szCaption, caption, MENUCAPTIONSIZE);
    item->functionPtr     = function;
    item->functionDataPtr = data;
    TextMenuAddItem(menu, item);
    item->nextAllocatedItem  = menu->firstAllocatedItem;
    menu->firstAllocatedItem = item;
    return item;
}

TEXTMENUITEM* addChildMenu(TEXTMENU* menu, const char* caption, TEXTMENU* childMenu) {
    TEXTMENUITEM* item = addMenuItem(menu, caption, DrawChildTextMenu, childMenu);

    item->childMenu    = childMenu;
    return item;
}

TEXTMENUITEM* addMenuItemWithValue(TEXTMENU* menu, const char* caption, void (*function)(void*), int value) {
    int*          data = malloc(sizeof(int));
    TEXTMENUITEM* item = addMenuItem(menu, caption, function, data);

    *data              = value;
    item->dataPtrAlloc = true;
    return item;
}

TEXTMENUITEM* addMenuSetting(TEXTMENU* menu, const char* caption, const char* value, void (*select)(void*), void (*left)(void*), void (*right)(void*)) {
    TEXTMENUITEM* item = addMenuItem(menu, caption, select, NULL);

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

TEXTMENUITEM* addMenuSlider(TEXTMENU* menu, const char* caption, const char* value, void (*left)(void*), void (*right)(void*)) {
    TEXTMENUITEM* item      = addMenuSetting(menu, caption, value, NULL, left, right);

    item->functionLTPtr     = left;
    item->functionLTDataPtr = item->szParameter;
    item->functionRTPtr     = right;
    item->functionRTDataPtr = item->szParameter;
    return item;
}

static const char* getYesNoText(bool enabled) {
    return enabled ? "Yes" : "No";
}

void setMenuToggleText(void* itemStr, bool enabled) {
    strcpy(itemStr, getYesNoText(enabled));
}

TEXTMENUITEM* addMenuToggle(TEXTMENU* menu, const char* caption, bool enabled, void (*toggle)(void*)) {
    return addMenuSetting(menu, caption, getYesNoText(enabled), toggle, toggle, toggle);
}

#define FITTING_CAPTION_MAX 256

static bool fitsScreen(const char* caption, uint32_t maxWidth) {
    char wide[MENUCAPTIONSIZE + 2] = "\2"; // Menus are drawn with big characters

    if (strlen(caption) > MENUCAPTIONSIZE) {
        return false;
    }
    strcpy(&wide[1], caption);
    return BootVideoGetStringTotalWidth(wide) <= maxWidth;
}

void setFittingCaption(char* caption, const char* text, uint32_t indent) {
    const uint32_t maxWidth = vmode.width - 2 * vmode.xmargin - indent;
    char           clean[FITTING_CAPTION_MAX], shortened[FITTING_CAPTION_MAX + 4];
    uint32_t       length;

    for (length = 0; text[length] != '\0' && length < sizeof(clean) - 1; length++) {
        clean[length] = (text[length] < ' ' || text[length] > '~') ? '?' : text[length];
    }
    clean[length] = '\0';
    strcpy(shortened, clean);

    for (uint32_t kept = length; kept > 2 && fitsScreen(shortened, maxWidth) == false; kept--) {
        const uint32_t tail = (kept - 1) / 2;
        const uint32_t head = kept - 1 - tail;
        memcpy(shortened, clean, head);
        memcpy(&shortened[head], "...", 3);
        strcpy(&shortened[head + 3], &clean[length - tail]);
    }
    strncpy(caption, shortened, MENUCAPTIONSIZE); // Already zeroed
}

// Draw one line of a table, text gets split at each tab
static void drawTableRow(const TEXTMENU* menu, const char* text) {
    const uint32_t posY = VIDEO_CURSOR_POSY;

    for (uint32_t i = 0; i < menu->columnCount; i++) {
        char           cell[MENUCAPTIONSIZE + 1];
        uint32_t       length = 0;
        const uint32_t left   = (vmode.width - menu->tableWidth) / 2 + menu->columns[i].x;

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
static void drawTableHeader(const TEXTMENU* menu) {
    const uint32_t left = (vmode.width - menu->tableWidth) / 2;

    VIDEO_ATTR          = COLOR_GRAY;
    drawTableRow(menu, menu->columnTitles);

    // 2 lines thick so it doesn't flicker on interlaced TVs
    BootVideoFillRectangle(left, VIDEO_CURSOR_POSY, menu->tableWidth, 2, COLOR_GRAY);
    VIDEO_CURSOR_POSY += 4;
}

static void drawUncommittedChanges(void) {
    const uint8_t count = countUncommittedChanges();

    if (count > 0) {
        VIDEO_CURSOR_POSY = vmode.height - 30;
        VIDEO_CURSOR_POSX = vmode.width - 480;
        VIDEO_ATTR        = COLOR_GRAY;
        printk("Uncommitted changes: %u", count);
    }
}

// The value goes on its own line if the caption has a ':', except in the first characters: "F: drive" stays complete.
static void textMenuLCDPrint(TEXTMENU* menu, TEXTMENUITEM* selectedItem) {
    const char* caption  = selectedItem->szCaption;
    bool        hasValue = false;

    if (xLCD.enable != 1 || LPCmodSettings.LCDsettings.customTextBoot != 0) {
        return;
    }

    char line[xLCD.LineSize + 1];
    line[xLCD.LineSize] = '\0';
    memset(line, ' ', xLCD.LineSize);
    for (int i = 0; caption[i] != '\0' && hasValue == false; i++) {
        if (i < xLCD.LineSize) {
            line[i] = caption[i] == '\t' ? ' ' : caption[i];
        }
        hasValue = caption[i] == ':' && i >= 7;
    }

    xLCD.PrintLine(1, JUSTIFYLEFT, menu->szCaption);
    if (LPCmodSettings.LCDsettings.nbLines >= 4) {
        xLCD.PrintLine(2, JUSTIFYLEFT, line);
        if (hasValue) {
            int length = strlen(selectedItem->szParameter);

            if (length > xLCD.LineSize) {
                length = xLCD.LineSize;
            }
            memset(line, ' ', xLCD.LineSize);
            memcpy(&line[xLCD.LineSize - length], selectedItem->szParameter, length); // On the right
            xLCD.PrintLine(3, JUSTIFYLEFT, line);
        } else {
            xLCD.ClearLine(3);
        }
    } else if (LPCmodSettings.LCDsettings.nbLines == 2) {
        xLCD.PrintLine(1, JUSTIFYLEFT, line); // Instead of the title
    }
}

static uint32_t getItemColor(const TEXTMENUITEM* item, bool isSelected) {
    if (isSelected) {
        return item->isWarning ? COLOR_ORANGE : COLOR_YELLOW; // Orange so that a warning still stands out, or yellow
    }
    if (item->isWarning || item->noSelect == NOSELECTERROR) {
        return COLOR_LIGHT_RED;
    }
    return COLOR_WHITE;
}

static int getVisibleCount(const TEXTMENU* menu) {
    return menu->visibleCount != 0 ? menu->visibleCount : DEFAULT_VISIBLE_COUNT;
}

int getFittingItemCount(void) {
    return (vmode.height - TITLE_TOP - TITLE_HEIGHT - BOTTOM_MARGIN) / LINE_HEIGHT;
}

// Next to the items that were just drawn, from top to the cursor
static void drawMenuScrollBar(const TEXTMENU* menu, const TEXTMENUITEM* firstVisibleMenuItem, uint32_t top) {
    uint32_t first = 0, count = 0;
    uint32_t left = vmode.width - SCROLL_BAR_MARGIN - SCROLL_BAR_WIDTH;

    for (const TEXTMENUITEM* item = menu->firstMenuItem; item != NULL; item = item->nextMenuItem) {
        if (item == firstVisibleMenuItem) {
            first = count;
        }
        count++;
    }
    if (menu->columns != NULL) {
        left = (vmode.width + menu->tableWidth) / 2 + 2 * SCROLL_BAR_GAP;
    }
    drawScrollBar(left, top, VIDEO_CURSOR_POSY - top, first, getVisibleCount(menu), count);
}

static void TextMenuDraw(TEXTMENU* menu, TEXTMENUITEM* firstVisibleMenuItem, TEXTMENUITEM* selectedItem) {
    const int     visibleCount = getVisibleCount(menu);
    TEXTMENUITEM* item         = firstVisibleMenuItem;

    VIDEO_LEFT_MARGIN          = 0;
    VIDEO_CURSOR_POSX          = 19 << 2; // In bytes, must be a multiple of 4 or colours get shifted
    VIDEO_CURSOR_POSY          = TITLE_TOP;
    VIDEO_ATTR                 = COLOR_PURPLE;
    printk("\2          %s\n\2", menu->szCaption);
    VIDEO_CURSOR_POSY += 20;

    if (menu->columns != NULL) {
        drawTableHeader(menu);
    }

    const uint32_t top = VIDEO_CURSOR_POSY;
    for (int i = 0; i < visibleCount && item != NULL; i++) {
        VIDEO_ATTR = getItemColor(item, item == selectedItem);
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

    drawMenuScrollBar(menu, firstVisibleMenuItem, top);

    if (menu->hideUncommittedChangesLabel == false) {
        drawUncommittedChanges();
    }
    textMenuLCDPrint(menu, selectedItem);
}

static TEXTMENUITEM* getLastVisible(const TEXTMENU* menu, TEXTMENUITEM* firstVisibleMenuItem) {
    TEXTMENUITEM* last = firstVisibleMenuItem;

    for (int i = 1; i < getVisibleCount(menu) && last->nextMenuItem != NULL; i++) {
        last = last->nextMenuItem;
    }
    return last;
}

static void clearMenu(void) {
    BootVideoClearScreen(0, 0xffff);
    VIDEO_ATTR = COLOR_WHITE;
}

// Did a function set the 'Quit the menu' flag?
static bool mustClose(void) {
    const bool isSet = breakOutOfMenu != 0;

    breakOutOfMenu   = 0;
    return isSet;
}

// For left, right and the triggers. Returns true if the menu has to be closed.
static bool runSideAction(void (*function)(void*), void* data) {
    if (function == NULL) {
        return false;
    }
    VIDEO_ATTR = COLOR_WHITE;
    function(data);
    clearMenu();
    return mustClose();
}

void TextMenu(TEXTMENU* menu, TEXTMENUITEM* selectedItem) {
    TEXTMENUITEM* firstVisible = menu->firstMenuItem;
    TEXTMENUITEM* selected     = selectedItem != NULL ? selectedItem : menu->firstMenuItem;

    if (menu->firstMenuItem == NULL) { // Nothing to show or select
        breakOutOfMenu = 0;
        return;
    }

    BootVideoClearScreen(0, 0xffff);
    TextMenuDraw(menu, firstVisible, selected);
    repeat_xpad_stop();

    while (cromwellLoop()) {
        if (repeat_xpad_BUTTON(TRIGGER_XPAD_PAD_UP) == 1) {
            if (selected->previousMenuItem == NULL) {
                continue;
            }
            if (selected == firstVisible) {
                firstVisible = selected->previousMenuItem;
                BootVideoClearScreen(0, 0xffff);
            }
            selected = selected->previousMenuItem;
        } else if (repeat_xpad_BUTTON(TRIGGER_XPAD_PAD_DOWN) == 1) {
            if (selected->nextMenuItem == NULL || selected->nextMenuItem->noSelect != 0) {
                continue;
            }
            if (selected == getLastVisible(menu, firstVisible)) {
                firstVisible = firstVisible->nextMenuItem;
                BootVideoClearScreen(0, 0xffff);
            }
            selected = selected->nextMenuItem;
        } else if (risefall_xpad_BUTTON(TRIGGER_XPAD_KEY_A) == 1 || risefall_xpad_STATE(XPAD_STATE_START) == 1) {
            clearMenu();
            if (selected->functionPtr != NULL) {
                selected->functionPtr(selected->functionDataPtr);
                repeat_xpad_stop();
                clearMenu();
            }
            // Even without a function: DrawLargeHDDTextMenu() sets the flag before it opens the menu
            if (mustClose()) {
                return;
            }
        } else if (risefall_xpad_BUTTON(TRIGGER_XPAD_PAD_LEFT) == 1) {
            if (runSideAction(selected->functionLeftPtr, selected->functionLeftDataPtr)) {
                return;
            }
        } else if (risefall_xpad_BUTTON(TRIGGER_XPAD_PAD_RIGHT) == 1) {
            if (runSideAction(selected->functionRightPtr, selected->functionRightDataPtr)) {
                return;
            }
        } else if (risefall_xpad_BUTTON(TRIGGER_XPAD_TRIGGER_RIGHT) == 1) {
            wait_ms(50); // Limits the speed, holding a trigger repeats without a delay
            if (runSideAction(selected->functionRTPtr, selected->functionRTDataPtr)) {
                return;
            }
        } else if (risefall_xpad_BUTTON(TRIGGER_XPAD_TRIGGER_LEFT) == 1) {
            wait_ms(50);
            if (runSideAction(selected->functionLTPtr, selected->functionLTDataPtr)) {
                return;
            }
        } else if (risefall_xpad_BUTTON(TRIGGER_XPAD_KEY_B) == 1 || risefall_xpad_STATE(XPAD_STATE_BACK) == 1) {
            clearMenu();
            lastConfirmedQuestion[0] = 0;
            return;
        } else {
            continue; // Nothing pressed, nothing to draw
        }

        TextMenuDraw(menu, firstVisible, selected);
    }
}
