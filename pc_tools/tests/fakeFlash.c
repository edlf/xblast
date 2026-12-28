// Based on the FlashSimulator tool by cromwelldev

#include "fakeFlash.h"
#include "FlashLowLevel.h"
#include "string.h"
#include "tests.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/modchip/BootLPCMod.h"
#include "xblast/modchip/Xenium.h"

FakeFlash           flash;
unsigned char       flashMemory[XENIUM_FLASH_SIZE];
unsigned char       xeniumBank;
unsigned char       xeniumLED;
unsigned int        flashEraseCount;

static unsigned int bankStart;
static unsigned int busyReads;
static bool         isLeavingRecovery;

// What the chip returns when it's read
static enum {
    ReadMode_Data,
    ReadMode_ID,
    ReadMode_Status // 28xxx only
} readMode;

static unsigned char command;    // Waits for the write that completes it
static unsigned int  unlockStep; // 29xxx: 0xAA and 0x55 come before each command
static bool          isErasing;  // 29xxx: 0x80 was received, the next command says what to erase
static unsigned char status;     // 28xxx: status register. 29xxx: toggles while busy

void                 resetFlash(void) {
    memset(&flash, 0, sizeof(flash));
    flash.size        = FLASH_SIZE;
    flash.sectorErase = true;
    flash.blockErase  = true;
    flash.chipErase   = true;
    flash.sectorSize  = 4 * 1024;
    flash.brokenByte  = -1;
    flashEraseCount   = 0;

    bankStart         = 0;
    busyReads         = 0;
    isLeavingRecovery = false;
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

void resetXeniumFlash(unsigned char bootBank) {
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

// A20 to A18 depend on the bank, as in the VHDL of OpenXenium
static unsigned int getXeniumAddress(unsigned int address) {
    static const struct {
        unsigned int start, size;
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

unsigned char ReadFromIO(unsigned short port) {
    if (flash.isXenium && port == 0xEE) {
        return 0x55;
    }
    if (flash.isXenium && port == 0xEF) {
        return 0x80 | xeniumBank; // Recovery switch open
    }
    return 0xFF;
}

void WriteToIO(unsigned short port, unsigned char value) {
    CHECK(flash.isXenium && (port == 0xEE || port == 0xEF));
    if (port == 0xEE) {
        xeniumLED = value;
    } else if (port == 0xEF) {
        CHECK((value & 0xF0) == 0); // LCD connector
        if (flash.isRecoverySticky && xeniumBank == 10 && isLeavingRecovery == false) {
            isLeavingRecovery = true;
            return;
        }
        isLeavingRecovery = false;
        xeniumBank        = value;
    }
}

// Address in the whole chip
static unsigned int getAddress(unsigned int address) {
    if (flash.isXenium) {
        return getXeniumAddress(address);
    }
    if (bankStart + address >= flash.size) {
        CHECK(false); // Out of the chip
    }
    return (bankStart + address) % flash.size;
}

static void erase(unsigned int address, unsigned int size) {
    memset(&flashMemory[address & ~(size - 1)], 0xFF, size);
    flashEraseCount++;
    busyReads = 10;
}

static void program(unsigned int address, unsigned char byte) {
    flashMemory[address] &= byte; // Only an erase can set bits
    busyReads = 1;
}

// Chips from flashtypes.h
static unsigned char readID(unsigned int address) {
    if (flash.isXenium) {
        return address == 0 ? 0x01 : address == 2 ? 0xC4
                                                  : 0;
    }
    if (address == 0) {
        return flash.is28xxx ? 0x89 : flash.sectorSize != 4 * 1024 ? 0x01
                                                                   : 0xBF;
    }
    if (address == 1) {
        return flash.is28xxx ? 0xA6 : flash.sectorSize != 4 * 1024 ? 0xD5
                                  : flash.size == 256 * 1024       ? 0x52
                                                                   : 0x5B;
    }
    // Master lock, then the one of each block
    return flash.is28xxx && flash.isLocked && (address == 3 || address % (64 * 1024) == 2);
}

static void write29xxx(unsigned int address, unsigned char byte) {
    const unsigned int commandAddress = address & (flash.isXenium ? 0xFFF : 0x7FFF);
    const unsigned int unlock1        = flash.isXenium ? 0xAAA : 0x5555;
    const unsigned int unlock2        = flash.isXenium ? 0x555 : 0x2AAA;

    if (command == 0xA0) {
        command = 0;
        if (address != flash.brokenByte) {
            program(address, byte);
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
            readMode = ReadMode_ID;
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

static void write28xxx(unsigned int address, unsigned char byte) {
    const unsigned char lastCommand = command;
    const unsigned char problem     = flash.hasNoVpp ? 0x08 : flash.isLocked ? 0x02
                                                                             : 0;

    command                         = 0;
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

void FlashLowLevel_BusWrite(unsigned int address, unsigned char byte) {
    if (flash.isWriteProtected) {
        return;
    }
    if (busyReads != 0) {
        if (flash.is28xxx == false || byte != 0x70) {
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

unsigned char FlashLowLevel_ReadByte(unsigned int address) {
    if (busyReads != 0) {
        busyReads--;
        if (flash.is28xxx) {
            return status & ~0x80;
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
        return flashMemory[getAddress(address)];
    }
}

// Same condition as the real one: without a modchip, there is a single bank.
void switchOSBank(FlashBank bank) {
    if (isXenium()) {
        Xenium_selectBank(bank);
    } else if (isXBlastOnLPC()) {
        bankStart = bank == FlashBank_512Bank ? BANK512_START : bank == FlashBank_256Bank ? BANK256_START
                                                                                          : BANKOS_START;
    }
}
