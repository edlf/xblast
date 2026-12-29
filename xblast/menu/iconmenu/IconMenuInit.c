// SPDX-License-Identifier: GPL-2.0-or-later

/* This is where you should customise the menu, by adding your own icons.
 * listIcons() in IconMenu.c chooses the ones that are shown.
 */

#include "BootIde.h"
#include "IconMenu.h"
#include "MenuActions.h"
#include "MenuInits.h"
#include "config.h"
#include "video.h"
#include "xblast/PowerManagement.h"
#include <stddef.h>
#include <stdlib.h>

static IconPicture getXeniumIconPicture(uint32_t bankSize) {
    if (bankSize == 256 * 1024) {
        return ICON_BANK_256KB;
    }
    if (bankSize == 1024 * 1024) {
        return ICON_BANK_1MB;
    }
    return ICON_BANK_512KB;
}

static ICON* createBankIcon(IconPicture picture, uint8_t bank, void (*boot)(void* bank)) {
    ICON* icon            = calloc(1, sizeof(ICON));

    icon->picture         = picture;
    icon->bankID          = bank;
    icon->functionPtr     = boot;
    icon->functionDataPtr = &icon->bankID;
    return icon;
}

void IconMenuInit(void) {
    selectedIcon           = NULL;

    icon512BankIcon        = createBankIcon(ICON_BANK_512KB, BNK512, assertBankScriptExecBankBoot);
    icon256BankIcon        = createBankIcon(ICON_BANK_256KB, BNK256, assertBankScriptExecBankBoot);
    iconSplitTSOPBank0Icon = createBankIcon(ICON_TSOP, BNKTSOPSPLIT0, assertBankScriptExecTSOPBoot);
    iconSplitTSOPBank1Icon = createBankIcon(ICON_TSOP, BNKTSOPSPLIT1, assertBankScriptExecTSOPBoot);
    iconFullTSOPBankIcon   = createBankIcon(ICON_TSOP, BNKFULLTSOP, assertBankScriptExecTSOPBoot);
    for (int i = 0; i < XENIUM_BANK_COUNT; i++) {
        iconXeniumBankIcons[i] = createBankIcon(getXeniumIconPicture(xeniumBanks[i].size), xeniumBanks[i].bank, assertBankScriptExecBankBoot);
    }

    advancedMenuIcon                  = calloc(1, sizeof(ICON));
    advancedMenuIcon->picture         = ICON_MENU;
    advancedMenuIcon->szCaption       = "Menu";
    advancedMenuIcon->bankID          = NOBNKID;
    advancedMenuIcon->functionPtr     = AdvancedMenu;
    advancedMenuIcon->functionDataPtr = TextMenuInit();
}

static void freeIcon(ICON** icon) {
    free(*icon);
    *icon = NULL;
}

void IconMenuFree(void) {
    if (advancedMenuIcon != NULL) {
        freeTextMenuAllocMem(advancedMenuIcon->functionDataPtr);
    }
    freeIcon(&advancedMenuIcon);
    freeIcon(&icon512BankIcon);
    freeIcon(&icon256BankIcon);
    freeIcon(&iconSplitTSOPBank0Icon);
    freeIcon(&iconSplitTSOPBank1Icon);
    freeIcon(&iconFullTSOPBankIcon);
    for (int i = 0; i < XENIUM_BANK_COUNT; i++) {
        freeIcon(&iconXeniumBankIcons[i]);
    }
    selectedIcon = NULL;
}
