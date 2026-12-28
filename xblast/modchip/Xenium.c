/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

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

static unsigned char bootBank; // Register value

const XeniumBank    *getXeniumBank(FlashBank bank) {
    for (int i = 0; i < XENIUM_BANK_COUNT; i++) {
        if (xeniumBanks[i].bank == bank) {
            return &xeniumBanks[i];
        }
    }
    return NULL;
}

static unsigned char readBankRegister(void) {
    return ReadFromIO(XENIUM_CONTROL) & XENIUM_BANK_MASK;
}

// The other bits of the register go to the LCD connector. They are 0 at power up, and can't be read back.
static void writeBankRegister(unsigned char value) {
    WriteToIO(XENIUM_CONTROL, value);
}

bool Xenium_isDetected(void) {
    return ReadFromIO(XENIUM_LED) == XENIUM_LED_READ_VALUE;
}

void Xenium_init(void) {
    bootBank = readBankRegister();
}

unsigned int Xenium_getBankSize(FlashBank bank) {
    if (bank == FlashBank_OSBank) {
        const XeniumBank *userBank = getXeniumBank(XENIUM_BANK_FLAG | bootBank);
        return userBank != NULL ? userBank->size : 256 * 1024;
    }

    const XeniumBank *userBank = getXeniumBank(bank);
    return userBank != NULL ? userBank->size : 0;
}

void Xenium_selectBank(FlashBank bank) {
    if (bank == FlashBank_OSBank) {
        writeBankRegister(bootBank);
    } else if (getXeniumBank(bank) != NULL) {
        writeBankRegister(bank & XENIUM_BANK_MASK);
    }
}

void Xenium_selectRecoveryBank(void) {
    writeBankRegister(XENIUM_BANK_RECOVERY);
}

void Xenium_leaveRecoveryBank(void) {
    writeBankRegister(XENIUM_BANK_LOADER); // As PrometheOS does
    writeBankRegister(bootBank);
}

void Xenium_selectBootBank(FlashBank bank) {
    if (bank < BOOTFROMTSOP) {
        writeBankRegister(XENIUM_BANK_TSOP);
    } else {
        Xenium_selectBank(bank);
    }
}

bool Xenium_isSharing(FlashBank bank, FlashBank otherBank) {
    const XeniumBank *first  = getXeniumBank(bank);
    const XeniumBank *second = getXeniumBank(otherBank);

    return first != NULL && second != NULL &&
           first->start < second->start + second->size && second->start < first->start + first->size;
}

bool Xenium_isUsedByOS(FlashBank bank) {
    return isXBE() == false && Xenium_isSharing(bank, XENIUM_BANK_FLAG | bootBank);
}

bool Xenium_canWrite(FlashBank bank) {
    if (bank == FlashBank_OSBank) {
        // Started from the XBE, this is the bank of the BIOS that was running. Could be XeniumOS.
        return isXBE() == false && readBankRegister() == bootBank;
    }
    return getXeniumBank(bank) != NULL && Xenium_isUsedByOS(bank) == false && readBankRegister() == (bank & XENIUM_BANK_MASK);
}

bool Xenium_canSaveSettings(void) {
    return isXBE() == false && getXeniumBank(XENIUM_BANK_FLAG | bootBank) == NULL;
}

void Xenium_setLED(unsigned char ledColor) {
    unsigned char value;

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
