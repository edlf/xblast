// SPDX-License-Identifier: GPL-2.0-or-later

#include "BootVideo.h"
#include "MenuInits.h"
#include "drivers/usb/sys/xpad.h"
#include "lib/cromwell/cromString.h"
#include "lib/cromwell/cromSystem.h"
#include "string.h"
#include "video.h"
#include "xblast/modchip/xblastDebug.h"
#include <stddef.h>
#include <stdlib.h>

#define FOOTER_TOP  44 // From the bottom of the screen
#define LINE_HEIGHT 16

void AdvancedMenu(void* textmenu) {
    TextMenu((TEXTMENU*)textmenu, NULL);
}

void DrawChildTextMenu(void* menu) {
    TEXTMENU* menuPtr = (TEXTMENU*)menu;
    TextMenu(menuPtr, menuPtr->firstMenuItem);
}

void ResetDrawChildTextMenu(TEXTMENU* menu) {
    TextMenu(menu, menu->firstMenuItem);
    freeTextMenuAllocMem(menu);
    debugSPIPrint(DEBUG_GENERAL_UI, "Returning to previous menu\n");
}

void DrawLargeHDDTextMenu(uint8_t drive) {
    breakOutOfMenu = 1;
    LargeHDDMenuDynamic((void*)&drive);
    // Memory allocation freeing is done in ResetDrawChildTextMenu which is called by LargeHDDMenuInit.
}

void freeTextMenuAllocMem(TEXTMENU* menu) {
    TEXTMENUITEM* currentItem;
    TEXTMENUITEM* nextItem;

    if (menu == NULL) {
        return;
    }

    debugSPIPrint(DEBUG_GENERAL_UI, "freeing menu %s\n", menu->szCaption);
    for (currentItem = menu->firstAllocatedItem; currentItem != NULL; currentItem = nextItem) {
        nextItem = currentItem->nextAllocatedItem;
        debugSPIPrint(DEBUG_GENERAL_UI, "free menu item : %s\n", currentItem->szCaption);
        freeTextMenuAllocMem(currentItem->childMenu);
        if (currentItem->dataPtrAlloc) {
            debugSPIPrint(DEBUG_GENERAL_UI, "free alloc param\n");
            free(currentItem->functionDataPtr);
        }
        free(currentItem);
    }
    free(menu);
}

void drawTitle(const char* title, uint32_t color) {
    VIDEO_ATTR = color;
    centerScreenPrintk(TITLE_TOP, "\2%s", title);

    VIDEO_LEFT_MARGIN = PAGE_MARGIN;
    VIDEO_CURSOR_POSX = vmode.xmargin + PAGE_MARGIN;
    VIDEO_CURSOR_POSY = TITLE_TOP + TITLE_HEIGHT;
}

void UiHeader(const char* title) {
    BootVideoClearScreen(0, 0xffff);
    drawTitle(title, COLOR_YELLOW);
}

void printCenteredBlock(const char* text) {
    char     line[128];
    uint32_t width = 0;

    for (const char* start = text; *start != '\0';) {
        const char*  end    = strchr(start, '\n');
        const size_t length = end != NULL ? end - start : strlen(start);

        if (length < sizeof(line)) {
            memcpy(line, start, length);
            line[length]             = '\0';
            const uint32_t lineWidth = BootVideoGetStringTotalWidth(line);
            if (lineWidth > width) {
                width = lineWidth;
            }
        }
        start += end != NULL ? length + 1 : length;
    }

    const uint32_t left = width < vmode.width - 2 * vmode.xmargin ? (vmode.width - width) / 2 : vmode.xmargin;
    VIDEO_LEFT_MARGIN   = left - vmode.xmargin;
    VIDEO_CURSOR_POSX   = left;
    BootVideoChunkedPrint(text);
}

void UIFooter(void) {
    uint32_t top = vmode.height - FOOTER_TOP;

    if (top < VIDEO_CURSOR_POSY + LINE_HEIGHT) {
        top = VIDEO_CURSOR_POSY + LINE_HEIGHT;
    }
    VIDEO_ATTR = COLOR_GRAY;
    centerScreenPrintk(top, "Press Button 'B' or 'Back' to return (keyboard: Esc).");
    while (cromwellLoop()) {
        if (risefall_xpad_BUTTON(TRIGGER_XPAD_KEY_B) == 1 || risefall_xpad_STATE(XPAD_STATE_BACK) == 1) {
            break;
        }
    }
}
