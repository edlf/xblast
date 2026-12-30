// SPDX-License-Identifier: GPL-2.0-or-later

#include "Xenium.h"
#include "BootLPCMod.h"
#include "LEDMenuActions.h"
#include "xblast/HardwareIdentifier.h"
#include <stddef.h>

// The lower half of a user bank value is what the register needs.
#define XENIUM_BANK_MASK     0x0Fu
#define XENIUM_BANK_TSOP     0x00u
#define XENIUM_BANK_LOADER   0x01u
#define XENIUM_BANK_RECOVERY 0x0Au
#define XENIUM_BANK_NONE     0x0Fu // Not a bank

#define XENIUM_LED_RED   0x01u
#define XENIUM_LED_GREEN 0x02u

const XeniumBank xeniumBanks[XENIUM_BANK_COUNT] = {
    {FlashBank_Xenium256Bank1, 0x000000,  256 * 1024, "256KB bank 1", "BNKXENIUM256_1"},
    {FlashBank_Xenium256Bank2, 0x040000,  256 * 1024, "256KB bank 2", "BNKXENIUM256_2"},
    {FlashBank_Xenium256Bank3, 0x080000,  256 * 1024, "256KB bank 3", "BNKXENIUM256_3"},
    {FlashBank_Xenium256Bank4, 0x0C0000,  256 * 1024, "256KB bank 4", "BNKXENIUM256_4"},
    {FlashBank_Xenium512Bank1, 0x000000,  512 * 1024, "512KB bank 1", "BNKXENIUM512_1"},
    {FlashBank_Xenium512Bank2, 0x080000,  512 * 1024, "512KB bank 2", "BNKXENIUM512_2"},
    { FlashBank_Xenium1MBBank, 0x000000, 1024 * 1024,     "1MB bank",   "BNKXENIUM1MB"},
};

static uint8_t    bootBank;     // Register value
static uint8_t    selectedBank; // Last one that was written

const XeniumBank* getXeniumBank(FlashBank bank) {
    for (int i = 0; i < XENIUM_BANK_COUNT; i++) {
        if (xeniumBanks[i].bank == bank) {
            return &xeniumBanks[i];
        }
    }
    return NULL;
}

// The other bits of the register go to the LCD connector. They are 0 at power up, and can't be read back.
static void writeBankRegister(uint8_t value) {
    if (selectedBank == XENIUM_BANK_RECOVERY && value != XENIUM_BANK_RECOVERY) {
        WriteToIO(XENIUM_CONTROL, XENIUM_BANK_LOADER); // As PrometheOS does. A console kept reading the recovery bank without this.
    }
    WriteToIO(XENIUM_CONTROL, value);
    selectedBank = value;
}

static uint8_t readBankRegister(void) {
    uint8_t value = ReadFromIO(XENIUM_CONTROL) & XENIUM_BANK_MASK;

    // A 1.6 with an OpenXenium returned 0xFF right after the ID of the flash chip was read. The bank was still the same.
    if (value == XENIUM_BANK_NONE) {
        writeBankRegister(selectedBank);
        value = ReadFromIO(XENIUM_CONTROL) & XENIUM_BANK_MASK;
    }
    return value;
}

bool Xenium_isDetected(void) {
    return ReadFromIO(XENIUM_LED) == XENIUM_LED_READ_VALUE;
}

void Xenium_init(void) {
    bootBank     = ReadFromIO(XENIUM_CONTROL) & XENIUM_BANK_MASK;
    selectedBank = bootBank;
}

const XeniumBank* Xenium_getUserBank(void) {
    return isXBE() ? NULL : getXeniumBank(XENIUM_BANK_FLAG | bootBank);
}

bool Xenium_isSystemBank(FlashBank bank) {
    return bank == FlashBank_XeniumMain || bank == FlashBank_XeniumRecovery;
}

bool Xenium_isRecoveryBank(FlashBank bank) {
    return bank == FlashBank_XeniumRecovery || (bank == FlashBank_OSBank && bootBank == XENIUM_BANK_RECOVERY);
}

const char* Xenium_getBankName(FlashBank bank) {
    if (bank == FlashBank_OSBank) {
        bank = XENIUM_BANK_FLAG | bootBank;
    }
    if (bank == FlashBank_XeniumMain) {
        return "Main bank";
    }
    if (bank == FlashBank_XeniumRecovery) {
        return "Recovery bank";
    }
    return getXeniumBank(bank) != NULL ? getXeniumBank(bank)->name : "XBlast OS bank";
}

uint32_t Xenium_getBankSize(FlashBank bank) {
    if (Xenium_isSystemBank(bank)) {
        return 256 * 1024;
    }
    if (bank == FlashBank_OSBank) {
        const XeniumBank* userBank = getXeniumBank(XENIUM_BANK_FLAG | bootBank);
        return userBank != NULL ? userBank->size : 256 * 1024;
    }

    const XeniumBank* userBank = getXeniumBank(bank);
    return userBank != NULL ? userBank->size : 0;
}

void Xenium_selectBank(FlashBank bank) {
    if (bank == FlashBank_OSBank) {
        writeBankRegister(bootBank);
    } else if (getXeniumBank(bank) != NULL || Xenium_isSystemBank(bank)) {
        writeBankRegister(bank & XENIUM_BANK_MASK);
    }
}

void Xenium_selectBootBank(FlashBank bank) {
    if (isTSOPBank(bank)) {
        writeBankRegister(XENIUM_BANK_TSOP);
    } else {
        Xenium_selectBank(bank);
    }
}

bool Xenium_isSharing(FlashBank bank, FlashBank otherBank) {
    const XeniumBank* first  = getXeniumBank(bank);
    const XeniumBank* second = getXeniumBank(otherBank);

    return first != NULL && second != NULL &&
           first->start < second->start + second->size && second->start < first->start + first->size;
}

bool Xenium_isUsedByOS(FlashBank bank) {
    if (isXBE()) {
        return false;
    }
    return bank == (XENIUM_BANK_FLAG | bootBank) || Xenium_isSharing(bank, XENIUM_BANK_FLAG | bootBank);
}

bool Xenium_canWrite(FlashBank bank) {
    if (bank == FlashBank_OSBank) {
        // Started from the XBE, this is the bank of the BIOS that was running. Could be XeniumOS.
        return isXBE() == false && readBankRegister() == bootBank;
    }
    if (getXeniumBank(bank) == NULL && Xenium_isSystemBank(bank) == false) {
        return false;
    }
    return Xenium_isUsedByOS(bank) == false && readBankRegister() == (bank & XENIUM_BANK_MASK);
}

bool Xenium_canSaveSettings(void) {
    return isXBE() == false && Xenium_getUserBank() == NULL && Xenium_isRecoveryBank(FlashBank_OSBank) == false;
}

void Xenium_setLED(uint8_t ledColor) {
    uint8_t value;

    switch (ledColor) {
    case LED_OFF:
        value = 0;
        break;
    case LED_RED:
        value = XENIUM_LED_RED;
        break;
    case LED_GREEN:
        value = XENIUM_LED_GREEN;
        break;
    default: // It can't cycle by itself
        value = XENIUM_LED_RED | XENIUM_LED_GREEN;
        break;
    }
    WriteToIO(XENIUM_LED, value);
}
