/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#include "BootVideo.h"
#include "MenuInits.h"
#include "drivers/usb/sys/xpad.h"
#include "lib/cromwell/cromString.h"
#include "lib/cromwell/cromSystem.h"
#include "video.h"
#include "xblast/modchip/xblastDebug.h"
#include <stddef.h>
#include <stdlib.h>

void AdvancedMenu(void *textmenu) {
    TextMenu((TEXTMENU *)textmenu, NULL);
}

void DrawChildTextMenu(void *menu) {
    TEXTMENU *menuPtr = (TEXTMENU *)menu;
    TextMenu(menuPtr, menuPtr->firstMenuItem);
}

void ResetDrawChildTextMenu(TEXTMENU *menu) {
    TextMenu(menu, menu->firstMenuItem);
    freeTextMenuAllocMem(menu);
    debugSPIPrint(DEBUG_GENERAL_UI, "Returning to previous menu\n");
}

void DrawLargeHDDTextMenu(unsigned char drive) {
    breakOutOfMenu = 1;
    LargeHDDMenuDynamic((void *)&drive);
    // Memory allocation freeing is done in ResetDrawChildTextMenu which is called by LargeHDDMenuInit.
}

void freeTextMenuAllocMem(TEXTMENU *menu) {
    TEXTMENUITEM *currentItem;
    TEXTMENUITEM *nextItem;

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

void UiHeader(char *title) {
    BootVideoClearScreen(&jpegBackdrop, 0, 0xffff);
    VIDEO_ATTR = 0xffffef37;
    printk("\n\n\2       %s\2\n\n\n", title);
}

void UIFooter(void) {
    VIDEO_ATTR = 0xffc8c8c8;
    printk("\n\n           Press Button 'B' or 'Back' to return (keyboard: Esc).");
    while (cromwellLoop()) {
        if (risefall_xpad_BUTTON(TRIGGER_XPAD_KEY_B) == 1 || risefall_xpad_STATE(XPAD_STATE_BACK) == 1) {
            break;
        }
    }
}
