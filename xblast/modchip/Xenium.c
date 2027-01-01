// SPDX-License-Identifier: GPL-2.0-or-later

#include "Xenium.h"
#include "LEDMenuActions.h"
#include "ModchipBanks.h"
#include "ModchipControl.h"
#include "xblast/HardwareIdentifier.h"
#include <stddef.h>

// The lower half of a user bank value is what the register needs.
#define XENIUM_BANK_MASK     0x0Fu
#define XENIUM_BANK_TSOP     0x00u
#define XENIUM_BANK_LOADER   0x01u
#define XENIUM_BANK_RECOVERY 0x0Au
#define XENIUM_BANK_NONE     0x0Fu // Not a bank
#define XENIUM_CONTROL_ZERO  0x40u // Always reads 0

#define XENIUM_LED_RED   0x01u
#define XENIUM_LED_GREEN 0x02u

const UserBank xeniumBanks[XENIUM_BANK_COUNT] = {
    {FlashBank_Xenium256Bank1, 0x000000,  256 * 1024, "256KB bank 1", "BNKXENIUM256_1", "256_1"},
    {FlashBank_Xenium256Bank2, 0x040000,  256 * 1024, "256KB bank 2", "BNKXENIUM256_2", "256_2"},
    {FlashBank_Xenium256Bank3, 0x080000,  256 * 1024, "256KB bank 3", "BNKXENIUM256_3", "256_3"},
    {FlashBank_Xenium256Bank4, 0x0C0000,  256 * 1024, "256KB bank 4", "BNKXENIUM256_4", "256_4"},
    {FlashBank_Xenium512Bank1, 0x000000,  512 * 1024, "512KB bank 1", "BNKXENIUM512_1", "512_1"},
    {FlashBank_Xenium512Bank2, 0x080000,  512 * 1024, "512KB bank 2", "BNKXENIUM512_2", "512_2"},
    { FlashBank_Xenium1MBBank, 0x000000, 1024 * 1024,     "1MB bank",   "BNKXENIUM1MB",   "1mb"},
    {FlashBank_Xenium512Bank3, 0x100000,  512 * 1024, "512KB bank 3", "BNKXENIUM512_3", "512_3"},
};

static uint8_t  bootBank;     // Register value
static uint8_t  selectedBank; // Last one that was written
static bool     isFlashUnknown;

const UserBank* getXeniumBank(FlashBank bank) {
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

static bool isBankKept(uint8_t value) {
    writeBankRegister(value);
    return (ReadFromIO(XENIUM_CONTROL) & XENIUM_BANK_MASK) == value;
}

bool Xenium_hasBankRegister(void) {
    const uint8_t bank = ReadFromIO(XENIUM_CONTROL) & XENIUM_BANK_MASK;
    bool          isKept;

    if (bank < XENIUM_BANK_LOADER || bank > XENIUM_BANK_RECOVERY) {
        return false; // Nothing was written, there would be no bank to go back to
    }
    selectedBank = bank;
    isKept       = isBankKept(FlashBank_Xenium256Bank4 & XENIUM_BANK_MASK) && isBankKept(FlashBank_Xenium1MBBank & XENIUM_BANK_MASK); // All the bits change
    writeBankRegister(bank);
    return isKept;
}

bool Xenium_isDetected(void) {
    return ReadFromIO(XENIUM_LED) == XENIUM_LED_READ_VALUE && (ReadFromIO(XENIUM_CONTROL) & XENIUM_CONTROL_ZERO) == 0 && Xenium_hasBankRegister();
}

void Xenium_init(void) {
    bootBank       = ReadFromIO(XENIUM_CONTROL) & XENIUM_BANK_MASK;
    selectedBank   = bootBank;
    isFlashUnknown = false;
}

void Xenium_setFlashUnknown(void) {
    isFlashUnknown = true;
}

FlashBank Xenium_getStartBank(void) {
    return XENIUM_BANK_FLAG | bootBank;
}

int Xenium_getUserBankCount(void) {
    const bool isXeniumOSGone = isXBE() == false && (Xenium_getStartBank() == FlashBank_XeniumMain || Xenium_getStartBank() == FlashBank_Xenium512Bank3);

    return isXeniumOSGone ? XENIUM_BANK_COUNT : XENIUM_BANK_COUNT - 1;
}

bool Xenium_isSystemBank(FlashBank bank) {
    return bank == FlashBank_XeniumMain || bank == FlashBank_XeniumRecovery;
}

bool Xenium_isRecoveryBank(FlashBank bank) {
    return bank == FlashBank_XeniumRecovery || (bank == FlashBank_OSBank && bootBank == XENIUM_BANK_RECOVERY);
}

uint32_t Xenium_getBankSize(FlashBank bank) {
    if (Xenium_isSystemBank(bank)) {
        return 256 * 1024;
    }
    if (bank == FlashBank_OSBank) {
        const UserBank* userBank = getXeniumBank(Xenium_getStartBank());
        return userBank != NULL ? userBank->size : 256 * 1024;
    }

    const UserBank* userBank = getXeniumBank(bank);
    return userBank != NULL ? userBank->size : 0;
}

void Xenium_selectBank(FlashBank bank) {
    if (bank == FlashBank_OSBank) {
        writeBankRegister(bootBank);
    } else if (isUserBank(bank) || Xenium_isSystemBank(bank)) {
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

bool Xenium_isUsedByOS(FlashBank bank) {
    if (isXBE()) {
        return false;
    }
    return bank == Xenium_getStartBank() || isSharingFlash(bank, Xenium_getStartBank());
}

bool Xenium_canWrite(FlashBank bank) {
    if (isFlashUnknown) {
        return false;
    }
    if (bank == FlashBank_OSBank) {
        // Started from the XBE, this is the bank of the BIOS that was running. Could be XeniumOS.
        return isXBE() == false && readBankRegister() == bootBank;
    }
    if (isUserBank(bank) == false && Xenium_isSystemBank(bank) == false) {
        return false;
    }
    return Xenium_isUsedByOS(bank) == false && readBankRegister() == (bank & XENIUM_BANK_MASK);
}

bool Xenium_canSaveSettings(void) {
    return isXBE() == false && isFlashUnknown == false && getXeniumBank(Xenium_getStartBank()) == NULL && Xenium_isRecoveryBank(FlashBank_OSBank) == false;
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
