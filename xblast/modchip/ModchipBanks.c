// SPDX-License-Identifier: GPL-2.0-or-later

#include "ModchipBanks.h"
#include "Xenium.h"
#include "XeniumBanks.h"
#include "xblast/HardwareIdentifier.h"
#include <stddef.h>

bool hasModchipBanks(void) {
    return isXBlastOnLPC() || isXenium();
}

const char* getStartBankName(void) {
    if (isXenium() && Xenium_getUserBank() != NULL) {
        return Xenium_getUserBank()->name;
    }
    return NULL;
}

uint8_t getDefaultBootBank(void) {
    if (isXBlastCompatible()) {
        return BNK512;
    }
    if (isXenium()) {
        return BNKOS; // Until the user picks one, there is no way to tell which banks have a BIOS
    }
    return NOBNKID;
}

bool isBankOfThisModchip(uint8_t bank) {
    if (isXenium()) {
        return bank == BNKOS || bank == BNKFULLTSOP || (getXeniumBank(bank) != NULL && Xenium_isUsedByOS(bank) == false);
    }
    return getXeniumBank(bank) == NULL;
}

uint32_t getModchipBankSize(FlashBank bank) {
    if (isXenium()) {
        return Xenium_getBankSize(bank);
    }

    switch (bank) {
    case FlashBank_OSBank:
    case FlashBank_256Bank:
        return 256 * 1024;
    case FlashBank_512Bank:
    case FlashBank_SplitTSOP0Bank:
    case FlashBank_SplitTSOP1Bank:
        return 512 * 1024;
    default:
        return 0;
    }
}

bool canWriteBank(FlashBank bank) {
    if (isXenium()) {
        return Xenium_canWrite(bank);
    }
    return true;
}

bool canEraseBank(FlashBank bank) {
    if (isXenium()) {
        return getXeniumBank(bank) != NULL && Xenium_isUsedByOS(bank) == false;
    }
    return isXBlastOnLPC() && (bank == FlashBank_512Bank || bank == FlashBank_256Bank);
}

void updateBankList(FlashBank bank, bool hasBIOS) {
    if (isXenium()) {
        XeniumBanks_setContent(bank, hasBIOS);
    }
}

const char* getBankListProblem(void) {
    if (isXenium() && XeniumBanks_isSaveFailed()) {
        return XeniumBanks_getSaveProblem();
    }
    return NULL;
}
