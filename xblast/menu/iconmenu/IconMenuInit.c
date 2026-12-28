// SPDX-License-Identifier: GPL-2.0-or-later

/* This is where you should customise the menu, by adding your own icons.
 * The code in IconMenu.c should normally be left alone.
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

static void initXeniumIcons(void) {
    for (int i = 0; i < XENIUM_BANK_COUNT; i++) {
        ICON* icon                       = calloc(1, sizeof(ICON));
        icon->picture                    = getXeniumIconPicture(xeniumBanks[i].size);
        icon->bankID                     = xeniumBanks[i].bank;
        icon->szCaption                  = malloc(XENIUM_CAPTION_SIZE);
        icon->functionPtr                = assertBankScriptExecBankBoot;
        icon->functionDataPtr            = malloc(sizeof(uint8_t));
        *(uint8_t*)icon->functionDataPtr = xeniumBanks[i].bank;
        icon->dataPtrAlloc               = true;
        iconXeniumBankIcons[i]           = icon;
    }
}

void IconMenuInit(void) {
    selectedIcon                                       = NULL;

    icon512BankIcon                                    = calloc(1, sizeof(ICON));
    icon512BankIcon->picture                           = ICON_BANK_512KB;
    icon512BankIcon->bankID                            = BNK512;
    icon512BankIcon->functionPtr                       = assertBankScriptExecBankBoot;
    icon512BankIcon->functionDataPtr                   = malloc(sizeof(uint8_t));
    *(uint8_t*)icon512BankIcon->functionDataPtr        = BNK512;
    icon512BankIcon->dataPtrAlloc                      = true;

    icon256BankIcon                                    = calloc(1, sizeof(ICON));
    icon256BankIcon->picture                           = ICON_BANK_256KB;
    icon256BankIcon->bankID                            = BNK256;
    icon256BankIcon->functionPtr                       = assertBankScriptExecBankBoot;
    icon256BankIcon->functionDataPtr                   = malloc(sizeof(uint8_t));
    *(uint8_t*)icon256BankIcon->functionDataPtr        = BNK256;
    icon256BankIcon->dataPtrAlloc                      = true;

    iconSplitTSOPBank0Icon                             = calloc(1, sizeof(ICON));
    iconSplitTSOPBank0Icon->picture                    = ICON_TSOP;
    iconSplitTSOPBank0Icon->bankID                     = BNKTSOPSPLIT0;
    iconSplitTSOPBank0Icon->functionPtr                = assertBankScriptExecTSOPBoot;
    iconSplitTSOPBank0Icon->functionDataPtr            = malloc(sizeof(uint8_t));
    *(uint8_t*)iconSplitTSOPBank0Icon->functionDataPtr = BNKTSOPSPLIT0;
    iconSplitTSOPBank0Icon->dataPtrAlloc               = true;

    iconSplitTSOPBank1Icon                             = calloc(1, sizeof(ICON));
    iconSplitTSOPBank1Icon->picture                    = ICON_TSOP;
    iconSplitTSOPBank1Icon->szCaption                  = "Boot OnBoard Bank1";
    iconSplitTSOPBank1Icon->bankID                     = BNKTSOPSPLIT1;
    iconSplitTSOPBank1Icon->functionPtr                = assertBankScriptExecTSOPBoot;
    iconSplitTSOPBank1Icon->functionDataPtr            = malloc(sizeof(uint8_t));
    *(uint8_t*)iconSplitTSOPBank1Icon->functionDataPtr = BNKTSOPSPLIT1;
    iconSplitTSOPBank1Icon->dataPtrAlloc               = true;

    iconFullTSOPBankIcon                               = calloc(1, sizeof(ICON));
    iconFullTSOPBankIcon->picture                      = ICON_TSOP;
    iconFullTSOPBankIcon->bankID                       = BNKFULLTSOP;
    iconFullTSOPBankIcon->functionPtr                  = assertBankScriptExecTSOPBoot;
    iconFullTSOPBankIcon->functionDataPtr              = malloc(sizeof(uint8_t));
    *(uint8_t*)iconFullTSOPBankIcon->functionDataPtr   = BNKFULLTSOP;
    iconFullTSOPBankIcon->dataPtrAlloc                 = true;

    advancedMenuIcon                                   = (ICON*)malloc(sizeof(ICON));
    advancedMenuIcon->picture                          = ICON_MENU;
    advancedMenuIcon->szCaption                        = "Menu";
    advancedMenuIcon->bankID                           = NOBNKID;
    advancedMenuIcon->functionPtr                      = AdvancedMenu;
    advancedMenuIcon->functionDataPtr                  = TextMenuInit();
    advancedMenuIcon->dataPtrAlloc                     = false;

    initXeniumIcons();
}

static void freeIcon(ICON** icon) {
    if (*icon == NULL) {
        return;
    }
    if ((*icon)->dataPtrAlloc) {
        free((*icon)->functionDataPtr);
    }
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
        if (iconXeniumBankIcons[i] != NULL) {
            free(iconXeniumBankIcons[i]->szCaption);
        }
        freeIcon(&iconXeniumBankIcons[i]);
    }
    selectedIcon = NULL;
}
