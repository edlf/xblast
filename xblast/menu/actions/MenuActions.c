// SPDX-License-Identifier: GPL-2.0-or-later

#include "BootVideo.h"
#include "MenuInits.h"
#include "drivers/usb/sys/xpad.h"
#include "lib/cromwell/cromString.h"
#include "lib/cromwell/cromSystem.h"
#include "video.h"
#include "xblast/modchip/xblastDebug.h"
#include <stddef.h>
#include <stdlib.h>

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
    VIDEO_LEFT_MARGIN = PAGE_MARGIN;
    VIDEO_CURSOR_POSX = vmode.xmargin + TITLE_LEFT;
    VIDEO_CURSOR_POSY = TITLE_TOP;
    VIDEO_ATTR        = color;
    printk("\2%s", title);

    VIDEO_CURSOR_POSX = vmode.xmargin + PAGE_MARGIN;
    VIDEO_CURSOR_POSY = TITLE_TOP + TITLE_HEIGHT;
}

void UiHeader(const char* title) {
    BootVideoClearScreen(0, 0xffff);
    drawTitle(title, COLOR_YELLOW);
}

void UIFooter(void) {
    VIDEO_ATTR = COLOR_GRAY;
    printk("\n\nPress Button 'B' or 'Back' to return (keyboard: Esc).");
    while (cromwellLoop()) {
        if (risefall_xpad_BUTTON(TRIGGER_XPAD_KEY_B) == 1 || risefall_xpad_STATE(XPAD_STATE_BACK) == 1) {
            break;
        }
    }
}
