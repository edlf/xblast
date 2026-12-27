// Based on the FlashSimulator tool by cromwelldev

#include "fakeFlash.h"
#include "FlashLowLevel.h"
#include "lib/LPCMod/BootLPCMod.h"
#include "string.h"
#include "tests.h"
#include "xblast/HardwareIdentifier.h"

FakeFlash           flash;
unsigned char       flashMemory[1024 * 1024];
unsigned int        flashEraseCount;

static unsigned int bankStart;
static unsigned int busyReads;

void                resetFlash(void) {
    flash.size             = sizeof(flashMemory);
    flash.isWriteProtected = false;
    flash.sectorErase      = true;
    flash.blockErase       = true;
    flash.chipErase        = true;
    flash.sectorSize       = 4 * 1024;
    flash.brokenByte       = -1;
    flashEraseCount        = 0;
    busyReads              = 0;

    memset(&flashMemory[BANK512_START], 0x51, 512 * 1024);
    memset(&flashMemory[BANK256_START], 0x25, 256 * 1024);
    memset(&flashMemory[BANKOS_START], 0x05, 256 * 1024);
    FlashLowLevel_Init();
}

// Address in the whole chip
static unsigned int getAddress(unsigned int address) {
    if (bankStart + address >= flash.size) {
        CHECK(false); // Out of the chip
    }
    return (bankStart + address) % flash.size;
}

static void erase(bool isSupported, unsigned int address, unsigned int size) {
    if (isSupported == false || flash.isWriteProtected) {
        return; // The driver finds out because it's never busy
    }
    memset(&flashMemory[address & ~(size - 1)], 0xFF, size);
    flashEraseCount++;
    busyReads = 10;
}

void FlashLowLevel_Init(void) {
    memset(&flashDevice, 0, sizeof(flashDevice));
    bankStart                                = 0;
    flashDevice.m_pbMemoryMappedStartAddress = flashMemory;
}

bool FlashLowLevel_ReadDevice(void) {
    if (flash.isWriteProtected) {
        return false;
    }
    flashDevice.flashType.m_bManufacturerId = 0xAA;
    flashDevice.flashType.m_bDeviceId       = 0x05;
    flashDevice.flashType.m_dwLengthInBytes = flash.size;
    flashDevice.flashType.m_support4KBErase = flash.sectorSize == 4 * 1024;
    strcpy(flashDevice.flashType.m_szFlashDescription, "Fake flash device");
    flashDevice.m_fIsBelievedCapableOfWriteAndErase = true;
    return true;
}

bool FlashLowLevel_DeviceIsBusy(void) {
    if (busyReads == 0) {
        return false;
    }
    busyReads--;
    return true;
}

void FlashLowLevel_InititiateSectorErase(unsigned int address) {
    erase(flash.sectorErase, getAddress(address), flash.sectorSize);
}

void FlashLowLevel_InititiateBlockErase(unsigned int address) {
    erase(flash.blockErase, getAddress(address), 64 * 1024);
}

void FlashLowLevel_InititiateChipErase(void) {
    erase(flash.chipErase, 0, flash.size);
}

void FlashLowLevel_WriteByte(unsigned char byte, unsigned int address) {
    const unsigned int chipAddress = getAddress(address);

    if (busyReads != 0) {
        CHECK(false); // Real chips ignore it
    }
    if (flash.isWriteProtected == false && chipAddress != flash.brokenByte) {
        flashMemory[chipAddress] &= byte; // Only an erase can set bits
        busyReads = 1;
    }
}

// Same condition as the real one: without a modchip, there is a single bank.
void switchOSBank(FlashBank bank) {
    if (isXBlastOnLPC()) {
        bankStart                                = bank == FlashBank_512Bank ? BANK512_START : bank == FlashBank_256Bank ? BANK256_START
                                                                                                                         : BANKOS_START;
        flashDevice.m_pbMemoryMappedStartAddress = &flashMemory[bankStart];
    }
}
