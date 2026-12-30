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
#define BOTTOM_MARGIN 63 // Has the number of uncommitted changes
#define LINE_HEIGHT   32 // Of big characters

#define SMALL_LINE_HEIGHT 16
#define TABLE_LINE_HEIGHT 4  // The line under the column titles, with the space under it
#define TABLE_BOTTOM      40 // Under the table
#define STATUS_TOP        (TITLE_TOP + TITLE_HEIGHT - 12)
#define STATUS_HEIGHT     24 // With the space under it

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

void* allocateForMenu(size_t size) {
    void* memory = calloc(1, size);

    if (memory == NULL) {
        UiHeader("Not enough memory.");
        printk("\n\nPlease turn off the console.");
        while (cromwellLoop()) // The power button still works
            ;
    }
    return memory;
}

TEXTMENU* newTextMenu(const char* caption) {
    TEXTMENU* menu = allocateForMenu(sizeof(TEXTMENU));

    strncpy(menu->szCaption, caption, MENUCAPTIONSIZE);
    return menu;
}

TEXTMENUITEM* addMenuItem(TEXTMENU* menu, const char* caption, void (*function)(void*), void* data) {
    TEXTMENUITEM* item = allocateForMenu(sizeof(TEXTMENUITEM));

    strncpy(item->szCaption, caption, MENUCAPTIONSIZE);
    item->functionPtr     = function;
    item->functionDataPtr = data;
    TextMenuAddItem(menu, item);
    return item;
}

TEXTMENUITEM* addChildMenu(TEXTMENU* menu, const char* caption, TEXTMENU* childMenu) {
    TEXTMENUITEM* item = addMenuItem(menu, caption, DrawChildTextMenu, childMenu);

    item->childMenu    = childMenu;
    return item;
}

TEXTMENUITEM* addMenuItemWithValue(TEXTMENU* menu, const char* caption, void (*function)(void*), int value) {
    int*          data = allocateForMenu(sizeof(int));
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
    const uint32_t maxWidth = vmode.width - indent;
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

        VIDEO_CURSOR_POSX = left - (menu->columns[i].rightAligned ? BootVideoGetStringTotalWidth(cell) : 0);
        VIDEO_CURSOR_POSY = posY;
        printk("%s", cell);

        if (*text == '\0') {
            break;
        }
        text++; // Skip the tab
    }

    VIDEO_CURSOR_POSX = vmode.xmargin + PAGE_MARGIN;
    VIDEO_CURSOR_POSY = posY + SMALL_LINE_HEIGHT;
}

// Column titles with a line under them
static void drawTableHeader(const TEXTMENU* menu) {
    const uint32_t left = (vmode.width - menu->tableWidth) / 2;

    VIDEO_ATTR          = COLOR_GRAY;
    drawTableRow(menu, menu->columnTitles);

    // 2 lines thick so it doesn't flicker on interlaced TVs
    BootVideoFillRectangle(left, VIDEO_CURSOR_POSY, menu->tableWidth, 2, COLOR_GRAY);
    VIDEO_CURSOR_POSY += TABLE_LINE_HEIGHT;
}

static void drawTableStatus(const TEXTMENU* menu) {
    VIDEO_CURSOR_POSY = STATUS_TOP;
    centerScreenPrintTwoColors("Status: ", COLOR_WHITE, menu->status, menu->statusColor);
    VIDEO_CURSOR_POSY = STATUS_TOP + STATUS_HEIGHT;
}

void useTableHeight(TEXTMENU* menu) {
    const uint32_t top = (menu->status != NULL ? STATUS_TOP + STATUS_HEIGHT : TITLE_TOP + TITLE_HEIGHT) + SMALL_LINE_HEIGHT + TABLE_LINE_HEIGHT;

    menu->visibleCount = (vmode.height - TABLE_BOTTOM - top) / SMALL_LINE_HEIGHT;
}

static void drawUncommittedChanges(void) {
    const uint8_t count = countUncommittedChanges();

    if (count > 0) {
        VIDEO_ATTR = COLOR_GRAY;
        centerScreenPrintk(vmode.height - 30, "Uncommitted changes: %u", count);
    }
}

// The value goes on its own line if the caption has a ':', except in the first characters: "F: drive" stays complete.
static void textMenuLCDPrint(TEXTMENU* menu, TEXTMENUITEM* selectedItem) {
    const char* caption  = selectedItem->szCaption;
    bool        hasValue = false;

    if (xLCD.enable == 0 || LPCmodSettings.LCDsettings.customTextBoot != 0) {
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

    WriteLCDLine(1, JUSTIFYLEFT, menu->szCaption);
    if (LPCmodSettings.LCDsettings.nbLines >= 4) {
        WriteLCDLine(2, JUSTIFYLEFT, line);
        if (hasValue) {
            int length = strlen(selectedItem->szParameter);

            if (length > xLCD.LineSize) {
                length = xLCD.LineSize;
            }
            memset(line, ' ', xLCD.LineSize);
            memcpy(&line[xLCD.LineSize - length], selectedItem->szParameter, length); // On the right
            WriteLCDLine(3, JUSTIFYLEFT, line);
        } else {
            WriteLCDClearLine(3);
        }
    } else if (LPCmodSettings.LCDsettings.nbLines == 2) {
        WriteLCDLine(1, JUSTIFYLEFT, line); // Instead of the title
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
    uint32_t left = vmode.width - MENU_MARGIN - SCROLL_BAR_WIDTH;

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

static void drawMenuBorder(const TEXTMENU* menu, uint32_t top) {
    const uint32_t gap  = BORDER_WIDTH + BORDER_GAP;
    const uint32_t left = MENU_MARGIN - gap;

    drawBorder(left, top - gap, vmode.width - 2 * left, getVisibleCount(menu) * LINE_HEIGHT + 2 * gap, COLOR_BORDER);
}

static uint32_t getTextWidth(const TEXTMENU* menu, const char* format, const char* caption, const char* value) {
    char text[2 * MENUCAPTIONSIZE + 4] = "\2";

    sprintf(&text[menu->smallChars ? 0 : 1], format, caption, value);
    return BootVideoGetStringTotalWidth(text);
}

static bool hasBrackets(const TEXTMENU* menu, const TEXTMENUITEM* item) {
    return menu->hasValueColumn && item->szParameter[0] != '\0';
}

static uint32_t getItemWidth(const TEXTMENU* menu, const TEXTMENUITEM* item) {
    // The space of the caption is narrow, so there's another one
    return getTextWidth(menu, hasBrackets(menu, item) ? "%s [%s]" : "%s%s", item->szCaption, item->szParameter);
}

// Next to the scroll bar if it would be under it
static uint32_t getCenteredLeft(const TEXTMENU* menu, uint32_t width) {
    const uint32_t left  = (vmode.width - width) / 2;
    uint32_t       right = vmode.width - MENU_MARGIN;
    int            count = 0;

    for (const TEXTMENUITEM* item = menu->firstMenuItem; item != NULL; item = item->nextMenuItem) {
        count++;
    }
    if (count > getVisibleCount(menu)) {
        right -= SCROLL_BAR_WIDTH + SCROLL_BAR_GAP;
    }

    if (width >= right - MENU_MARGIN) {
        return MENU_MARGIN;
    }
    return left + width <= right ? left : right - width;
}

// With a column of values, the widest item is in the center. The others start where it does, and their values end where it
// does. The menu only gets wider, and only moves if it doesn't fit, or it would jump each time a value is changed.
static void placeValueMenu(TEXTMENU* menu) {
    for (const TEXTMENUITEM* item = menu->firstMenuItem; item != NULL; item = item->nextMenuItem) {
        const uint32_t width = getItemWidth(menu, item);

        if (width > menu->width) {
            menu->width = width;
        }
    }
    if (menu->width > vmode.width - MENU_INDENT) {
        menu->width = vmode.width - MENU_INDENT; // Only the item that's too long goes further
    }
    if (menu->left == 0 || menu->left + menu->width > vmode.width - MENU_INDENT + MENU_MARGIN) {
        menu->left = getCenteredLeft(menu, menu->width);
    }
}

// Every item is in the center, except in lists of files and in menus with a column of values
static uint32_t getItemLeft(const TEXTMENU* menu, const TEXTMENUITEM* item) {
    if (menu->hasBorder) {
        return MENU_MARGIN;
    }
    if (menu->hasValueColumn) {
        return menu->left;
    }
    return getCenteredLeft(menu, getItemWidth(menu, item));
}

static void TextMenuDraw(TEXTMENU* menu, TEXTMENUITEM* firstVisibleMenuItem, TEXTMENUITEM* selectedItem) {
    const int     visibleCount = getVisibleCount(menu);
    TEXTMENUITEM* item         = firstVisibleMenuItem;

    drawTitle(menu->szCaption, COLOR_YELLOW);

    if (menu->status != NULL) {
        drawTableStatus(menu);
    }
    if (menu->columns != NULL) {
        drawTableHeader(menu);
    }

    const uint32_t top = VIDEO_CURSOR_POSY;
    if (menu->hasValueColumn) {
        placeValueMenu(menu);
    }
    if (menu->hasBorder) {
        drawMenuBorder(menu, top);
    }
    for (int i = 0; i < visibleCount && item != NULL; i++) {
        VIDEO_ATTR        = getItemColor(item, item == selectedItem);
        VIDEO_CURSOR_POSX = getItemLeft(menu, item);
        VIDEO_LEFT_MARGIN = VIDEO_CURSOR_POSX - vmode.xmargin;
        if (menu->columns != NULL) {
            char row[2 * MENUCAPTIONSIZE + 1];
            sprintf(row, "%s%s", item->szCaption, item->szParameter);
            drawTableRow(menu, row);
        } else if (hasBrackets(menu, item)) {
            const char* size = menu->smallChars ? "" : "\2";
            printk("%s%s", size, item->szCaption);
            if (getItemWidth(menu, item) <= menu->width) {
                VIDEO_CURSOR_POSX = menu->left + menu->width - getTextWidth(menu, "%s[%s]", "", item->szParameter);
            }
            printk("%s[%s]\n", size, item->szParameter);
        } else if (menu->smallChars) {
            printk("%s%s\n", item->szCaption, item->szParameter);
        } else {
            printk("\2%s%s\n", item->szCaption, item->szParameter);
        }
        item = item->nextMenuItem;
    }

    VIDEO_LEFT_MARGIN = PAGE_MARGIN; // For what the items open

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

// The one at the top of the screen when last is at the bottom
static TEXTMENUITEM* getFirstVisible(const TEXTMENU* menu, TEXTMENUITEM* last) {
    TEXTMENUITEM* first = last;

    for (int i = 1; i < getVisibleCount(menu) && first->previousMenuItem != NULL; i++) {
        first = first->previousMenuItem;
    }
    return first;
}

static bool canMoveDown(const TEXTMENUITEM* item) {
    return item->nextMenuItem != NULL && item->nextMenuItem->noSelect == 0;
}

static TEXTMENUITEM* getLastSelectable(TEXTMENUITEM* item) {
    while (canMoveDown(item)) {
        item = item->nextMenuItem;
    }
    return item;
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
    menu->left  = 0; // It's in the center again each time it's opened
    menu->width = 0;
    TextMenuDraw(menu, firstVisible, selected);
    stopButtonRepeat();

    while (cromwellLoop()) {
        if (isUpPressedOrRepeated()) {
            if (selected->previousMenuItem != NULL) {
                if (selected == firstVisible) {
                    firstVisible = selected->previousMenuItem;
                    BootVideoClearScreen(0, 0xffff);
                }
                selected = selected->previousMenuItem;
            } else if (isButtonRepeated()) {
                continue;
            } else { // Around to the last one
                selected     = getLastSelectable(selected);
                firstVisible = getFirstVisible(menu, selected);
                BootVideoClearScreen(0, 0xffff);
            }
        } else if (isDownPressedOrRepeated()) {
            if (canMoveDown(selected)) {
                if (selected == getLastVisible(menu, firstVisible)) {
                    firstVisible = firstVisible->nextMenuItem;
                    BootVideoClearScreen(0, 0xffff);
                }
                selected = selected->nextMenuItem;
            } else if (isButtonRepeated()) {
                continue;
            } else { // Around to the first one
                selected     = menu->firstMenuItem;
                firstVisible = selected;
                BootVideoClearScreen(0, 0xffff);
            }
        } else if (isHomePressed()) {
            selected     = menu->firstMenuItem;
            firstVisible = selected;
            BootVideoClearScreen(0, 0xffff);
        } else if (isEndPressed()) {
            selected     = getLastSelectable(selected);
            firstVisible = getFirstVisible(menu, selected);
            BootVideoClearScreen(0, 0xffff);
        } else if (isAcceptPressed()) {
            clearMenu();
            if (selected->functionPtr != NULL) {
                selected->functionPtr(selected->functionDataPtr);
                stopButtonRepeat();
                clearMenu();
            }
            // Even without a function: DrawLargeHDDTextMenu() sets the flag before it opens the menu
            if (mustClose()) {
                return;
            }
        } else if (isLeftPressed()) {
            if (runSideAction(selected->functionLeftPtr, selected->functionLeftDataPtr)) {
                return;
            }
        } else if (isRightPressed()) {
            if (runSideAction(selected->functionRightPtr, selected->functionRightDataPtr)) {
                return;
            }
        } else if (isRightTriggerHeld()) {
            wait_ms(50); // Limits the speed, holding a trigger repeats without a delay
            if (runSideAction(selected->functionRTPtr, selected->functionRTDataPtr)) {
                return;
            }
        } else if (isLeftTriggerHeld()) {
            wait_ms(50);
            if (runSideAction(selected->functionLTPtr, selected->functionLTDataPtr)) {
                return;
            }
        } else if (isCancelPressed()) {
            clearMenu();
            lastConfirmedQuestion[0] = 0;
            return;
        } else {
            continue; // Nothing pressed, nothing to draw
        }

        TextMenuDraw(menu, firstVisible, selected);
    }
}
