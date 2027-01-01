// SPDX-License-Identifier: GPL-2.0-or-later

#include "ModchipBanks.h"
#include "Modxo.h"
#include "PrometheOS.h"
#include "UserBanks.h"
#include "Xenium.h"
#include "string.h"
#include "xblast/HardwareIdentifier.h"
#include <stddef.h>

bool hasModchipBanks(void) {
    return isXBlastOnLPC() || hasUserBanks();
}

bool hasUserBanks(void) {
    return isXenium() || isModxo();
}

int getUserBankCount(void) {
    if (isXenium()) {
        return Xenium_getUserBankCount();
    }
    if (isModxo()) {
        return Modxo_getUserBankCount();
    }
    return 0;
}

const UserBank* getUserBank(int index) {
    return isModxo() ? &modxoBanks[index] : &xeniumBanks[index];
}

bool isUserBank(FlashBank bank) {
    for (int i = 0; i < getUserBankCount(); i++) {
        if (getUserBank(i)->bank == bank) {
            return true;
        }
    }
    return false;
}

const UserBank* findUserBank(FlashBank bank) {
    return getXeniumBank(bank) != NULL ? getXeniumBank(bank) : getModxoBank(bank);
}

const UserBank* findUserBankByCFGName(const char* name) {
    for (int i = 0; i < XENIUM_BANK_COUNT; i++) {
        if (strcmp(name, xeniumBanks[i].cfgName) == 0) {
            return &xeniumBanks[i];
        }
    }
    for (int i = 0; i < MODXO_BANK_COUNT; i++) {
        if (strcmp(name, modxoBanks[i].cfgName) == 0) {
            return &modxoBanks[i];
        }
    }
    return NULL;
}

bool isSharingFlash(FlashBank bank, FlashBank otherBank) {
    const UserBank* first  = findUserBank(bank);
    const UserBank* second = findUserBank(otherBank);

    return first != NULL && second != NULL &&
           first->start < second->start + second->size && second->start < first->start + first->size;
}

bool isUsedByOS(FlashBank bank) {
    if (isXenium()) {
        return Xenium_isUsedByOS(bank);
    }
    return isModxo() && Modxo_isUsedByOS(bank);
}

static FlashBank getStartBank(void) {
    return isModxo() ? Modxo_getStartBank() : Xenium_getStartBank();
}

const UserBank* getStartUserBank(void) {
    if (hasUserBanks() == false || isXBE()) {
        return NULL;
    }
    return findUserBank(getStartBank());
}

bool isSystemBank(FlashBank bank) {
    return Xenium_isSystemBank(bank) || bank == FlashBank_ModxoMain;
}

const char* getModchipBankName(FlashBank bank) {
    if (bank == FlashBank_OSBank) {
        bank = getStartBank();
    }
    if (bank == FlashBank_XeniumMain || bank == FlashBank_ModxoMain) {
        return "Main bank";
    }
    if (bank == FlashBank_XeniumRecovery) {
        return "Recovery bank";
    }
    return findUserBank(bank) != NULL ? findUserBank(bank)->name : "XBlast OS bank";
}

uint8_t getDefaultBootBank(void) {
    if (isXBlastCompatible()) {
        return BNK512;
    }
    if (hasUserBanks()) {
        return BNKOS; // Until the user picks one, there is no way to tell which banks have a BIOS
    }
    return NOBNKID;
}

// XBlast OS doesn't run from it
static bool isFreeUserBank(FlashBank bank) {
    return isUserBank(bank) && isUsedByOS(bank) == false;
}

bool isBankOfThisModchip(uint8_t bank) {
    if (hasUserBanks()) {
        return bank == BNKOS || bank == BNKFULLTSOP || isFreeUserBank(bank);
    }
    return findUserBank(bank) == NULL;
}

uint32_t getModchipBankSize(FlashBank bank) {
    if (isXenium()) {
        return Xenium_getBankSize(bank);
    }
    if (isModxo()) {
        return Modxo_getBankSize(bank);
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
    if (isModxo()) {
        return Modxo_canWrite(bank);
    }
    return true;
}

bool canEraseBank(FlashBank bank) {
    if (hasUserBanks()) {
        return isFreeUserBank(bank);
    }
    return isXBlastOnLPC() && (bank == FlashBank_512Bank || bank == FlashBank_256Bank);
}

void updateBankList(FlashBank bank, bool hasBIOS) {
    if (hasUserBanks()) {
        UserBanks_setContent(bank, hasBIOS);
    }
}

const char* getBankListProblem(void) {
    if (hasUserBanks() && UserBanks_isSaveFailed()) {
        return PrometheOS_getSaveProblem();
    }
    return NULL;
}
