// SPDX-License-Identifier: GPL-2.0-or-later

#include "Modxo.h"
#include "FlashLowLevel.h"
#include "ModchipBanks.h"
#include "ModchipControl.h"
#include "string.h"
#include "xblast/HardwareIdentifier.h"
#include <stddef.h>

#define KB 1024
#define MB (1024 * KB)

#define FIRMWARE_SIZE (256 * KB)
#define BANKS_PER_MB  7 // 4, 2 and 1 of each size

// Values of the bank register
#define MAIN_BANK       0x01u
#define FIRMWARE_BANK   0x00u
#define PROMETHEOS_BANK 0x03u // The end of PrometheOS
#define NUMBER_MASK     0x3Fu
#define SIZE_SHIFT      6

const UserBank modxoBanks[MODXO_BANK_COUNT] = {
    { (FlashBank)MODXO_256KB_BANK(1), 0x100000,  256 * KB,  "256KB bank 1",  "BNKMODXO256_1",  "256_1"},
    { (FlashBank)MODXO_256KB_BANK(2), 0x140000,  256 * KB,  "256KB bank 2",  "BNKMODXO256_2",  "256_2"},
    { (FlashBank)MODXO_256KB_BANK(3), 0x180000,  256 * KB,  "256KB bank 3",  "BNKMODXO256_3",  "256_3"},
    { (FlashBank)MODXO_256KB_BANK(4), 0x1C0000,  256 * KB,  "256KB bank 4",  "BNKMODXO256_4",  "256_4"},
    { (FlashBank)MODXO_512KB_BANK(1), 0x100000,  512 * KB,  "512KB bank 1",  "BNKMODXO512_1",  "512_1"},
    { (FlashBank)MODXO_512KB_BANK(2), 0x180000,  512 * KB,  "512KB bank 2",  "BNKMODXO512_2",  "512_2"},
    {   (FlashBank)MODXO_1MB_BANK(1), 0x100000, 1024 * KB,    "1MB bank 1",  "BNKMODXO1MB_1",  "1mb_1"},
    { (FlashBank)MODXO_256KB_BANK(5), 0x200000,  256 * KB,  "256KB bank 5",  "BNKMODXO256_5",  "256_5"},
    { (FlashBank)MODXO_256KB_BANK(6), 0x240000,  256 * KB,  "256KB bank 6",  "BNKMODXO256_6",  "256_6"},
    { (FlashBank)MODXO_256KB_BANK(7), 0x280000,  256 * KB,  "256KB bank 7",  "BNKMODXO256_7",  "256_7"},
    { (FlashBank)MODXO_256KB_BANK(8), 0x2C0000,  256 * KB,  "256KB bank 8",  "BNKMODXO256_8",  "256_8"},
    { (FlashBank)MODXO_512KB_BANK(3), 0x200000,  512 * KB,  "512KB bank 3",  "BNKMODXO512_3",  "512_3"},
    { (FlashBank)MODXO_512KB_BANK(4), 0x280000,  512 * KB,  "512KB bank 4",  "BNKMODXO512_4",  "512_4"},
    {   (FlashBank)MODXO_1MB_BANK(2), 0x200000, 1024 * KB,    "1MB bank 2",  "BNKMODXO1MB_2",  "1mb_2"},
    { (FlashBank)MODXO_256KB_BANK(9), 0x300000,  256 * KB,  "256KB bank 9",  "BNKMODXO256_9",  "256_9"},
    {(FlashBank)MODXO_256KB_BANK(10), 0x340000,  256 * KB, "256KB bank 10", "BNKMODXO256_10", "256_10"},
    {(FlashBank)MODXO_256KB_BANK(11), 0x380000,  256 * KB, "256KB bank 11", "BNKMODXO256_11", "256_11"},
    {(FlashBank)MODXO_256KB_BANK(12), 0x3C0000,  256 * KB, "256KB bank 12", "BNKMODXO256_12", "256_12"},
    { (FlashBank)MODXO_512KB_BANK(5), 0x300000,  512 * KB,  "512KB bank 5",  "BNKMODXO512_5",  "512_5"},
    { (FlashBank)MODXO_512KB_BANK(6), 0x380000,  512 * KB,  "512KB bank 6",  "BNKMODXO512_6",  "512_6"},
    {   (FlashBank)MODXO_1MB_BANK(3), 0x300000, 1024 * KB,    "1MB bank 3",  "BNKMODXO1MB_3",  "1mb_3"},
    {(FlashBank)MODXO_256KB_BANK(13), 0x400000,  256 * KB, "256KB bank 13", "BNKMODXO256_13", "256_13"},
    {(FlashBank)MODXO_256KB_BANK(14), 0x440000,  256 * KB, "256KB bank 14", "BNKMODXO256_14", "256_14"},
    {(FlashBank)MODXO_256KB_BANK(15), 0x480000,  256 * KB, "256KB bank 15", "BNKMODXO256_15", "256_15"},
    {(FlashBank)MODXO_256KB_BANK(16), 0x4C0000,  256 * KB, "256KB bank 16", "BNKMODXO256_16", "256_16"},
    { (FlashBank)MODXO_512KB_BANK(7), 0x400000,  512 * KB,  "512KB bank 7",  "BNKMODXO512_7",  "512_7"},
    { (FlashBank)MODXO_512KB_BANK(8), 0x480000,  512 * KB,  "512KB bank 8",  "BNKMODXO512_8",  "512_8"},
    {   (FlashBank)MODXO_1MB_BANK(4), 0x400000, 1024 * KB,    "1MB bank 4",  "BNKMODXO1MB_4",  "1mb_4"},
};

static uint8_t  bootBank; // Register value
static uint32_t flashSize;
static bool     isWorking; // Since the last erase or write

static uint32_t getSize(uint8_t registerValue) {
    return (256 * KB) << (registerValue >> SIZE_SHIFT);
}

static uint32_t getStart(uint8_t registerValue) {
    return (registerValue & NUMBER_MASK) * getSize(registerValue);
}

// If it's a bank of this flash chip, without a part of Modxo
static bool isBankValid(uint8_t registerValue) {
    return registerValue < MODXO_BANK_TSOP && getStart(registerValue) >= FIRMWARE_SIZE &&
           getStart(registerValue) + getSize(registerValue) <= flashSize;
}

// MODXO_BANK_TSOP if this modchip doesn't have it
static uint8_t getRegisterValue(FlashBank bank) {
    const UserBank* userBank = getModxoBank(bank);
    uint8_t         sizeBits = 0;

    if (bank == FlashBank_OSBank) {
        return bootBank;
    }
    if (bank == FlashBank_ModxoMain) {
        return MAIN_BANK;
    }
    if (userBank == NULL || userBank >= &modxoBanks[Modxo_getUserBankCount()]) {
        return MODXO_BANK_TSOP;
    }
    if (userBank->size == 512 * KB) {
        sizeBits = 1;
    } else if (userBank->size == 1024 * KB) {
        sizeBits = 2;
    }
    return (sizeBits << SIZE_SHIFT) | (userBank->start / userBank->size);
}

const UserBank* getModxoBank(FlashBank bank) {
    for (int i = 0; i < MODXO_BANK_COUNT; i++) {
        if (modxoBanks[i].bank == bank) {
            return &modxoBanks[i];
        }
    }
    return NULL;
}

// As many as in PrometheOS. The rest of a bigger chip isn't used.
int Modxo_getUserBankCount(void) {
    if (flashSize >= 16 * MB) {
        return MODXO_BANK_COUNT;
    }
    if (flashSize >= 8 * MB) {
        return 3 * BANKS_PER_MB;
    }
    if (flashSize >= 4 * MB) {
        return 2 * BANKS_PER_MB;
    }
    return flashSize >= 2 * MB ? BANKS_PER_MB : 0;
}

bool Modxo_isDetected(void) {
    FlashLowLevel_ReadByte(0); // PrometheOS does this first too
    return ReadFromIO(MODXO_ID) == MODXO_ID_VALUE;
}

// Its own code is always different from the BIOS we were started from. Without that, this is the flash of the TSOP: it
// doesn't change with the bank.
static bool isFlashVisible(void) {
    uint8_t firmware[256];
    bool    isDifferent = false;

    WriteToIO(MODXO_BANK, FIRMWARE_BANK);
    for (int i = 0; i < sizeof(firmware); i++) {
        firmware[i] = FlashLowLevel_ReadByte(i);
    }
    WriteToIO(MODXO_BANK, bootBank);
    for (int i = 0; i < sizeof(firmware); i++) {
        if (FlashLowLevel_ReadByte(i) != firmware[i]) {
            isDifferent = true;
        }
    }
    return isDifferent;
}

bool Modxo_init(void) {
    const uint8_t sizeInMB = ReadFromIO(MODXO_SIZE);

    bootBank               = ReadFromIO(MODXO_BANK);
    flashSize              = sizeInMB * MB;
    isWorking              = false;
    if (sizeInMB == 0 || (sizeInMB & (sizeInMB - 1)) != 0) { // Has to be a power of 2
        flashSize = 0;
        return false;
    }
    return isBankValid(bootBank) && isFlashVisible();
}

FlashBank Modxo_getStartBank(void) {
    if (bootBank == MAIN_BANK) {
        return FlashBank_ModxoMain;
    }
    for (int i = 0; i < Modxo_getUserBankCount(); i++) {
        if (getRegisterValue(modxoBanks[i].bank) == bootBank) {
            return modxoBanks[i].bank;
        }
    }
    return FlashBank_NoBank;
}

uint32_t Modxo_getBankSize(FlashBank bank) {
    const uint8_t value = getRegisterValue(bank);

    return isBankValid(value) ? getSize(value) : 0;
}

uint32_t Modxo_getFlashSize(void) {
    return flashSize;
}

void Modxo_selectBank(FlashBank bank) {
    const uint8_t value = getRegisterValue(bank);

    if (isBankValid(value)) {
        WriteToIO(MODXO_BANK, value);
    }
}

void Modxo_selectPrometheOS(void) {
    WriteToIO(MODXO_BANK, PROMETHEOS_BANK);
}

void Modxo_selectBootBank(FlashBank bank) {
    if (isTSOPBank(bank)) {
        WriteToIO(MODXO_BANK, MODXO_BANK_TSOP);
    } else {
        Modxo_selectBank(bank);
    }
}

bool Modxo_isUsedByOS(FlashBank bank) {
    const uint8_t value = getRegisterValue(bank);

    if (isXBE() || isBankValid(value) == false) {
        return false;
    }
    return getStart(value) < getStart(bootBank) + getSize(bootBank) && getStart(bootBank) < getStart(value) + getSize(value);
}

bool Modxo_canWrite(FlashBank bank) {
    const uint8_t value = getRegisterValue(bank);

    if (isBankValid(value) == false || ReadFromIO(MODXO_BANK) != value) {
        return false;
    }
    if (bank == FlashBank_OSBank) {
        return isXBE() == false; // Started from the XBE, this is the bank of the BIOS that was running
    }
    return Modxo_isUsedByOS(bank) == false;
}

bool Modxo_canSaveSettings(void) {
    return isXBE() == false && bootBank == MAIN_BANK;
}

// Asks the modchip each time. It would also erase and write its own firmware.
static bool canChange(uint32_t address) {
    const uint8_t value = ReadFromIO(MODXO_BANK);

    return isBankValid(value) && address < getSize(value);
}

void Modxo_eraseSector(uint32_t address) {
    if (canChange(address) == false) {
        return;
    }
    WriteToIO(MODXO_ERASE, 'D');
    WriteToIO(MODXO_ERASE, 'I');
    WriteToIO(MODXO_ERASE, 'E');
    WriteToIO(MODXO_ERASE, address / MODXO_SECTOR_SIZE);
    isWorking = true;
}

void Modxo_writeSector(uint32_t address, const uint8_t data[MODXO_SECTOR_SIZE]) {
    if (canChange(address) == false) {
        return;
    }
    // These go to a buffer. It still has the previous sector, so all of it is needed.
    for (uint32_t i = 0; i < MODXO_SECTOR_SIZE; i++) {
        FlashLowLevel_BusWrite(address + i, data[i]);
    }
    WriteToIO(MODXO_WRITE, address / MODXO_SECTOR_SIZE);
    isWorking = true;
}

bool Modxo_isBusy(void) {
    if (isWorking) {
        isWorking = ReadFromIO(MODXO_ERASE) != 0 || ReadFromIO(MODXO_WRITE) != 0;
    }
    return isWorking;
}
