// SPDX-License-Identifier: GPL-2.0-or-later

// Based on the FlashSimulator tool by cromwelldev

#include "fakeFlash.h"
#include "FlashLowLevel.h"
#include "fakes.h"
#include "string.h"
#include "tests.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/modchip/ModchipControl.h"
#include "xblast/modchip/Modxo.h"
#include "xblast/modchip/Xenium.h"

FakeFlash       flash;
uint8_t         flashMemory[MAX_FLASH_SIZE];
uint8_t         xeniumBank;
uint8_t         xeniumLED;
uint8_t         modxoBank;
uint32_t        flashEraseCount;
uint32_t        flashReadCount;

static uint32_t bankStart;
static uint32_t busyReads;
static bool     hasFailed; // flash.staysBusy
static bool     isLeavingRecovery;
static bool     isBankUnreadable; // Xenium: after the ID of the chip was read, as on a 1.6

// What the chip returns when it's read
static enum {
    ReadMode_Data,
    ReadMode_ID,
    ReadMode_Status // 28xxx only
} readMode;

static uint8_t  command;                        // Waits for the write that completes it
static uint32_t unlockStep;                     // 29xxx: 0xAA and 0x55 come before each command
static bool     isErasing;                      // 29xxx: 0x80 was received, the next command says what to erase
static uint8_t  modxoBuffer[MODXO_SECTOR_SIZE]; // What is written to the bank, until it goes to a sector
static uint32_t modxoEraseStep;                 // Of the 3 letters that come before the sector

static uint8_t  status; // 28xxx: status register. 29xxx: toggles while busy

void            resetFlash(void) {
    memset(&flash, 0, sizeof(flash));
    flash.size        = FLASH_SIZE;
    flash.sectorErase = true;
    flash.blockErase  = true;
    flash.chipErase   = true;
    flash.sectorSize  = 4 * 1024;
    flash.brokenByte  = -1;
    flash.stuckByte   = -1;
    flashEraseCount   = 0;

    bankStart         = 0;
    busyReads         = 0;
    hasFailed         = false;
    isLeavingRecovery = false;
    isBankUnreadable  = false;
    readMode          = ReadMode_Data;
    command           = 0;
    unlockStep        = 0;
    isErasing         = false;
    status            = 0x80;

    memset(&flashMemory[BANK512_START], 0x51, 512 * 1024);
    memset(&flashMemory[BANK256_START], 0x25, 256 * 1024);
    memset(&flashMemory[BANKOS_START], 0x05, 256 * 1024);
    FlashLowLevel_Init();
}

void resetXeniumFlash(uint8_t bootBank) {
    resetFlash();
    flash.isXenium   = true;
    flash.size       = XENIUM_FLASH_SIZE;
    flash.blockErase = false;
    flash.sectorSize = 64 * 1024;
    xeniumBank       = bootBank;
    xeniumLED        = 1;
    for (int i = 0; i < XENIUM_FLASH_SIZE; i += 64 * 1024) {
        memset(&flashMemory[i], 0x40 + i / (64 * 1024), 64 * 1024);
    }
}

void resetModxoFlash(uint8_t bootBank, uint32_t size) {
    resetFlash();
    flash.isModxo = true;
    flash.size    = size;
    modxoBank     = bootBank;
    memset(modxoBuffer, 0, sizeof(modxoBuffer));
    modxoEraseStep = 0;
    for (int i = 0; i < size; i += 64 * 1024) {
        memset(&flashMemory[i], i / (64 * 1024), 64 * 1024);
    }
}

// From the source code of its firmware: no limits at all, and a bank is repeated after its end
static uint32_t getModxoAddress(uint32_t address) {
    const uint32_t size = (256 * 1024) << (modxoBank >> 6);

    if (modxoBank >= 0xC0) {
        CHECK(false); // Silent
        return 0;
    }
    address = (modxoBank & 0x3F) * size + address % size;
    if (address >= flash.size) {
        CHECK(false);
        return 0;
    }
    return address;
}

// The sector is in the selected bank
static uint32_t getModxoSector(uint8_t sector) {
    const uint32_t address = getModxoAddress(sector * MODXO_SECTOR_SIZE);

    CHECK(sector * MODXO_SECTOR_SIZE < (256 * 1024) << (modxoBank >> 6));
    CHECK(address >= 256 * 1024); // The firmware of the modchip
    return address;
}

static uint8_t readModxo(uint16_t port) {
    switch (port) {
    case 0xDEAD:
        return 0xAF;
    case 0xDEAA:
        return modxoBank;
    case 0xDEAB:
        return flash.size / (1024 * 1024);
    case 0xDEAC:
    case 0xDEAE:
        fakeTime += flash.readTime;
        if (hasFailed) {
            return 1;
        }
        if (busyReads != 0) {
            busyReads--;
            return 1;
        }
        return 0;
    default:
        return 0xFF;
    }
}

// A20 to A18 depend on the bank, as in the VHDL of OpenXenium
static uint32_t getXeniumAddress(uint32_t address) {
    static const struct {
        uint32_t start, size;
    } banks[] = {
        {       0,           0},
        {0x180000,  256 * 1024},
        {0x100000,  512 * 1024},
        {0x000000,  256 * 1024},
        {0x040000,  256 * 1024},
        {0x080000,  256 * 1024},
        {0x0C0000,  256 * 1024},
        {0x000000,  512 * 1024},
        {0x080000,  512 * 1024},
        {0x000000, 1024 * 1024},
        {0x1C0000,  256 * 1024},
    };

    if (flash.isRecoverySticky && xeniumBank == 10) {
        address %= banks[xeniumBank].size; // Repeated, as in the real ones
    }
    if (xeniumBank == 0 || xeniumBank >= sizeof(banks) / sizeof(banks[0]) || address >= banks[xeniumBank].size) {
        CHECK(false); // Silent, unknown bank, or out of the bank
        return 0;
    }
    return banks[xeniumBank].start + address;
}

uint8_t ReadFromIO(uint16_t port) {
    if (flash.isModxo) {
        return readModxo(port);
    }
    if (flash.isXenium && port == 0xEE) {
        return flash.hasOtherLED ? 0xFF : 0x55;
    }
    if (flash.isXenium && port == 0xEF) {
        return isBankUnreadable ? 0xFF : 0x80 | xeniumBank; // Recovery switch open
    }
    return 0xFF;
}

// Address in the whole chip
static uint32_t getAddress(uint32_t address) {
    if (flash.isXenium) {
        return getXeniumAddress(address);
    }
    if (flash.isModxo) {
        return getModxoAddress(address);
    }
    if (bankStart + address >= flash.size) {
        CHECK(false); // Out of the chip
    }
    return (bankStart + address) % flash.size;
}

static void erase(uint32_t address, uint32_t size) {
    // The last 64KB of a Xenium is split: 32KB, 8KB, 8KB and 16KB
    if (flash.isXenium && size == 64 * 1024 && address >= 0x1F0000) {
        size = address < 0x1F8000 ? 32 * 1024 : address < 0x1FC000 ? 8 * 1024
                                                                   : 16 * 1024;
    }
    address &= ~(size - 1);
    memset(&flashMemory[address], 0xFF, size);
    if (flash.stuckByte >= address && flash.stuckByte < address + size) {
        flashMemory[flash.stuckByte] = 0;
        hasFailed                    = flash.staysBusy;
    }
    flashEraseCount++;
    busyReads = 10;
}

static void program(uint32_t address, uint8_t byte) {
    flashMemory[address] &= byte; // Only an erase can set bits
    busyReads = 1;
}

static void writeModxo(uint16_t port, uint8_t value) {
    static const uint8_t letters[] = {'D', 'I', 'E'};
    uint32_t             start;

    if (port == 0xDEAA) {
        CHECK(busyReads == 0 || hasFailed);
        modxoBank = value;
    } else if (port == 0xDEAC) {
        if (modxoEraseStep < sizeof(letters)) {
            modxoEraseStep = value == letters[modxoEraseStep] ? modxoEraseStep + 1 : 0;
            return;
        }
        modxoEraseStep = 0;
        CHECK(busyReads == 0);
        erase(getModxoSector(value), MODXO_SECTOR_SIZE);
    } else if (port == 0xDEAE) {
        CHECK(busyReads == 0);
        start = getModxoSector(value);
        for (uint32_t i = 0; i < MODXO_SECTOR_SIZE; i++) {
            if (start + i != flash.brokenByte) {
                program(start + i, modxoBuffer[i]);
            } else {
                hasFailed = flash.staysBusy;
            }
        }
        busyReads = 5;
    } else {
        CHECK(false);
    }
}

void WriteToIO(uint16_t port, uint8_t value) {
    if (flash.isModxo) {
        writeModxo(port, value);
        return;
    }
    CHECK(flash.isXenium && (port == 0xEE || port == 0xEF));
    if (port == 0xEE) {
        xeniumLED = value;
    } else if (port == 0xEF) {
        CHECK((value & 0xF0) == 0); // LCD connector
        isBankUnreadable = false;
        if (flash.isBankStuck) {
            return;
        }
        if (flash.isRecoverySticky && xeniumBank == 10 && isLeavingRecovery == false) {
            isLeavingRecovery = true;
            return;
        }
        isLeavingRecovery = false;
        xeniumBank        = value;
    }
}

// Chips from flashtypes.h
static uint8_t readID(uint32_t address) {
    if (flash.isXenium) {
        if (address == 0) {
            return flash.hasOtherChip ? 0xEE : flash.hasMacronixChip ? 0xC2
                                                                     : 0x01;
        }
        return address == 2 ? 0xC4 : 0;
    }
    if (address == 0) {
        return flash.is28xxx ? 0x89 : flash.sectorSize != 4 * 1024 ? 0x01
                                                                   : 0xBF;
    }
    if (address == 1 && flash.size == X3_FLASH_SIZE) {
        return flash.sectorSize != 4 * 1024 ? 0xAD : 0x4C; // The other one is a SST 49LF160C
    }
    if (address == 1) {
        return flash.is28xxx ? 0xA6 : flash.sectorSize != 4 * 1024 ? 0xD5
                                  : flash.size == 256 * 1024       ? 0x52
                                                                   : 0x5B;
    }
    // Master lock, then the one of each block
    return flash.is28xxx && flash.isLocked && (address == 3 || address % (64 * 1024) == 2);
}

static void write29xxx(uint32_t address, uint8_t byte) {
    const uint32_t commandAddress = address & (flash.isXenium ? 0xFFF : 0x7FFF);
    const uint32_t unlock1        = flash.isXenium ? 0xAAA : 0x5555;
    const uint32_t unlock2        = flash.isXenium ? 0x555 : 0x2AAA;

    if (command == 0xA0) {
        command = 0;
        if (address != flash.brokenByte) {
            program(address, byte);
        } else {
            hasFailed = flash.staysBusy;
        }
    } else if (byte == 0xF0) {
        readMode   = ReadMode_Data;
        unlockStep = 0;
        isErasing  = false;
    } else if (unlockStep == 0 && commandAddress == unlock1 && byte == 0xAA) {
        unlockStep = 1;
    } else if (unlockStep == 1 && commandAddress == unlock2 && byte == 0x55) {
        unlockStep = 2;
    } else if (unlockStep == 2 && isErasing) {
        unlockStep = 0;
        isErasing  = false;
        if (byte == 0x30 && flash.sectorErase) {
            erase(address, flash.sectorSize);
        } else if (byte == 0x50 && flash.blockErase) {
            erase(address, 64 * 1024);
        } else if (byte == 0x10 && commandAddress == unlock1 && flash.chipErase) {
            erase(0, flash.size);
        }
    } else if (unlockStep == 2 && commandAddress == unlock1) {
        unlockStep = 0;
        if (byte == 0x90) {
            readMode         = ReadMode_ID;
            isBankUnreadable = true;
        } else if (byte == 0x80) {
            isErasing = true;
        } else if (byte == 0xA0) {
            command = byte;
        }
    } else {
        unlockStep = 0;
        isErasing  = false;
    }
}

static void write28xxx(uint32_t address, uint8_t byte) {
    const uint8_t lastCommand = command;
    const uint8_t problem     = flash.hasNoVpp ? 0x08 : flash.isLocked ? 0x02
                                                                       : 0;

    command                   = 0;
    if (lastCommand == 0x40) {
        readMode = ReadMode_Status;
        if (problem != 0 || address == flash.brokenByte) {
            status |= 0x10 | problem;
        } else {
            program(address, byte);
        }
    } else if (lastCommand == 0x20) {
        readMode = ReadMode_Status;
        if (byte != 0xD0) {
            status |= 0x30; // Wrong sequence
        } else if (flash.blockErase == false) {
            status |= 0x20;
        } else if (problem != 0) {
            status |= 0x20 | problem;
        } else {
            erase(address, 64 * 1024);
        }
    } else if (byte == 0x40 || byte == 0x20) {
        command = byte;
    } else if (byte == 0x50) {
        status = 0x80;
    } else if (byte == 0x70) {
        readMode = ReadMode_Status;
    } else if (byte == 0x90) {
        readMode = ReadMode_ID;
    } else if (byte == 0xFF) {
        readMode = ReadMode_Data;
    }
}

void FlashLowLevel_BusWrite(uint32_t address, uint8_t byte) {
    if (flash.isWriteProtected) {
        return;
    }
    if (flash.isModxo) {
        CHECK(busyReads == 0);
        modxoBuffer[address % MODXO_SECTOR_SIZE] = byte;
        return;
    }
    if (hasFailed) {
        hasFailed = byte != 0xF0;
        busyReads = 0;
        return;
    }
    if (busyReads != 0) {
        if (flash.isStatusUnsteady == false && (flash.is28xxx == false || byte != 0x70)) {
            CHECK(false); // Real chips ignore it
        }
        return;
    }
    if (flash.is28xxx) {
        write28xxx(getAddress(address), byte);
    } else {
        write29xxx(getAddress(address), byte);
    }
}

uint8_t FlashLowLevel_ReadByte(uint32_t address) {
    flashReadCount++;
    fakeTime += flash.readTime;
    if (flash.isTSOP) {
        return address * 3;
    }
    if (flash.isModxo) {
        CHECK(busyReads == 0);
        return flashMemory[getModxoAddress(address)];
    }
    if (hasFailed) {
        status ^= 0x40;
        return status;
    }
    if (busyReads != 0) {
        busyReads--;
        if (flash.is28xxx) {
            return status & ~0x80;
        }
        if (flash.isStatusUnsteady && busyReads == 4) {
            return status;
        }
        status ^= 0x40;
        return status;
    }
    switch (readMode) {
    case ReadMode_ID:
        return readID(address);
    case ReadMode_Status:
        return status;
    default:
        if (flash.isXenium && xeniumBank == 10 && flash.lostReads != 0) {
            flash.lostReads--;
            return 0xFF;
        }
        return flashMemory[getAddress(address)];
    }
}

// Same condition as the real one: without a modchip, there is a single bank.
void switchOSBank(FlashBank bank) {
    if (isXenium()) {
        Xenium_selectBank(bank);
    } else if (isModxo()) {
        Modxo_selectBank(bank);
    } else if (isXBlastOnLPC()) {
        bankStart = bank == FlashBank_512Bank ? BANK512_START : bank == FlashBank_256Bank ? BANK256_START
                                                                                          : BANKOS_START;
    }
}
