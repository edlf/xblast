// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * FlashLowLevel.c
 *
 *  Created on: Oct 18, 2016
 *      Author: cromwelldev
 */

#include "FlashLowLevel.h"
#include "flashtypes.h"
#include "string.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/modchip/Modxo.h"
#include "xblast/modchip/xblastDebug.h"

// 29xxx chips. Two writes unlock the chip before each command.

#define CMD_29XXX_ERASE        0x80 // Followed by one of the next three
#define CMD_29XXX_ERASE_CHIP   0x10
#define CMD_29XXX_ERASE_SECTOR 0x30
#define CMD_29XXX_ERASE_BLOCK  0x50
#define CMD_29XXX_READ_ID      0x90
#define CMD_29XXX_WRITE        0xA0
#define CMD_29XXX_RESET        0xF0

#define STATUS_29XXX_TOGGLE 0x40 // Changes on each read while the chip is busy

// 28xxx chips

#define CMD_28XXX_ERASE         0x20
#define CMD_28XXX_CONFIRM_ERASE 0xD0
#define CMD_28XXX_WRITE         0x40
#define CMD_28XXX_CLEAR_STATUS  0x50
#define CMD_28XXX_READ_STATUS   0x70
#define CMD_28XXX_READ_ID       0x90
#define CMD_28XXX_RESET         0xFF

#define STATUS_28XXX_LOCKED   0x02
#define STATUS_28XXX_NO_VPP   0x08
#define STATUS_28XXX_PROBLEMS 0x7E // Any of them, with the two above
#define STATUS_28XXX_READY    0x80

FlashDevice    flashDevice;

static bool    is28xxx;       // The commands to use
static bool    isByteMode;    // 16-bit chip on a 8-bit bus. Its registers are twice as far.
static bool    isFirstStatus; // 29xxx: two reads are needed to see if the status changes
static uint8_t lastStatus;

static void    writeBus(uint32_t address, uint8_t byte) {
    debugSPIPrint(DEBUG_FLASH_LOWLEVEL, "W %04X=%02X\n", address, byte);
    FlashLowLevel_BusWrite(address, byte);
}

static void unlock29xxx(void) {
    writeBus(isByteMode ? 0xAAAA : 0x5555, 0xAA);
    writeBus(isByteMode ? 0x5555 : 0x2AAA, 0x55);
}

static void send29xxx(uint8_t command) {
    unlock29xxx();
    writeBus(isByteMode ? 0xAAAA : 0x5555, command);
}

// The write after this one says what to erase
static void startErase29xxx(void) {
    send29xxx(CMD_29XXX_ERASE);
    unlock29xxx();
}

static void send28xxx(uint8_t command) {
    writeBus(0x5555, command);
}

static void eraseBlock28xxx(uint32_t address) {
    send28xxx(CMD_28XXX_CLEAR_STATUS);
    writeBus(address, CMD_28XXX_ERASE);
    writeBus(address, CMD_28XXX_CONFIRM_ERASE);
}

void FlashLowLevel_Init(void) {
    is28xxx    = false;
    isByteMode = false;
    memset(&flashDevice, 0, sizeof(flashDevice));
}

void FlashLowLevel_SetByteMode(bool enable) {
    isByteMode = enable;
}

void FlashLowLevel_Reset(void) {
    if (isModxo()) {
        return; // There is nothing to leave
    }
    if (is28xxx) {
        send28xxx(CMD_28XXX_RESET);
    } else {
        send29xxx(CMD_29XXX_RESET);
    }
    isFirstStatus = true;
}

static void readID(uint8_t* manufacturerId, uint8_t* deviceId) {
    FlashLowLevel_Reset();
    if (is28xxx) {
        send28xxx(CMD_28XXX_READ_ID);
        *manufacturerId = FlashLowLevel_ReadByte(0);
        send28xxx(CMD_28XXX_READ_ID);
        *deviceId = FlashLowLevel_ReadByte(1);
    } else {
        send29xxx(CMD_29XXX_READ_ID);
        *manufacturerId = FlashLowLevel_ReadByte(0);
        *deviceId       = FlashLowLevel_ReadByte(isByteMode ? 2 : 1);
        writeBus(0x5555, CMD_29XXX_RESET);
    }
}

// Fills flashDevice
static bool findType(uint8_t manufacturerId, uint8_t deviceId) {
    for (uint32_t i = 0; i < sizeof(flashTypes) / sizeof(flashTypes[0]); i++) {
        if (flashTypes[i].manufacturerId == manufacturerId && flashTypes[i].deviceId == deviceId) {
            flashDevice.type       = flashTypes[i];
            flashDevice.problem[0] = '\0';
            return true;
        }
    }
    return false;
}

static void readLocks28xxx(void) {
    uint32_t length;

    send28xxx(CMD_28XXX_READ_ID);
    if (FlashLowLevel_ReadByte(3) == 0) { // Master lock
        return;
    }

    length = sprintf(flashDevice.problem, "Master Lock SET  Block(64KB) Locks: ");
    for (uint32_t block = 0; block < flashDevice.type.size; block += 64 * 1024) {
        send28xxx(CMD_28XXX_READ_ID);
        length += sprintf(&flashDevice.problem[length], "%u", FlashLowLevel_ReadByte(block + 2) & 1);
    }
    send28xxx(CMD_28XXX_CLEAR_STATUS);
}

static void setModxoDevice(void) {
    memset(&flashDevice, 0, sizeof(flashDevice)); // Its chip has no such ID
    strcpy(flashDevice.type.name, "Modxo");
    flashDevice.type.size = Modxo_getFlashSize();
    flashDevice.type.kind = FLASH_MODXO;
}

bool FlashLowLevel_ReadDevice(void) {
    uint8_t manufacturerId, deviceId;

    if (isModxo()) {
        setModxoDevice();
        return true;
    }

    // With both kinds of commands, first the one that is used now
    for (int i = 0; i < 2; i++) {
        readID(&manufacturerId, &deviceId);
        debugSPIPrint(DEBUG_FLASH_LOWLEVEL, "is28xxx=%u  manufacturer=0x%02X  device=0x%02X\n", is28xxx, manufacturerId, deviceId);

        if (findType(manufacturerId, deviceId)) {
            if (flashDevice.type.kind == FLASH_28XXX) {
                is28xxx = true; // Some also answer to the 29xxx command (for example Sharp LH28F008SCT)
                readLocks28xxx();
                send28xxx(CMD_28XXX_RESET);
            }
            debugSPIPrint(DEBUG_FLASH_LOWLEVEL, "Found %s. %s\n", flashDevice.type.name, flashDevice.problem);
            return true;
        }
        is28xxx = is28xxx == false;
    }

    debugSPIPrint(DEBUG_FLASH_LOWLEVEL, "Device not found...\n");
    // It can still be read. Leave ID mode, and don't use the 28xxx commands: on a write protected chip, the status
    // they read is BIOS data and the device could look busy forever.
    is28xxx = false;
    send29xxx(CMD_29XXX_RESET);
    send28xxx(CMD_28XXX_RESET);
    return false;
}

static bool isBusy28xxx(void) {
    send28xxx(CMD_28XXX_READ_STATUS);
    lastStatus = FlashLowLevel_ReadByte(0);
    if ((lastStatus & STATUS_28XXX_READY) == 0) {
        return true;
    }

    send28xxx(CMD_28XXX_CLEAR_STATUS);
    send28xxx(CMD_28XXX_RESET);

    if (lastStatus & STATUS_28XXX_NO_VPP) {
        strcpy(flashDevice.problem, "This chip requires +5V on pin 11 (Vpp).");
    } else if ((lastStatus & STATUS_28XXX_LOCKED) && flashDevice.problem[0] != '\0') {
        // Keep the details of the locks
    } else if (lastStatus & STATUS_28XXX_PROBLEMS) {
        sprintf(flashDevice.problem, "Chip status: 0x%02X", lastStatus);
    }
    return false;
}

static bool isBusy29xxx(void) {
    const uint8_t previousStatus = lastStatus;

    lastStatus                   = FlashLowLevel_ReadByte(0);
    if (isFirstStatus || (previousStatus & STATUS_29XXX_TOGGLE) != (lastStatus & STATUS_29XXX_TOGGLE)) {
        isFirstStatus = false;
        return true;
    }

    isFirstStatus = true;
    return false;
}

bool FlashLowLevel_DeviceIsBusy(void) {
    if (isModxo()) {
        return Modxo_isBusy();
    }
    return is28xxx ? isBusy28xxx() : isBusy29xxx();
}

void FlashLowLevel_WriteByte(uint32_t address, uint8_t byte) {
    if (isModxo()) {
        return;
    }
    if (is28xxx) {
        writeBus(address, CMD_28XXX_WRITE);
    } else {
        send29xxx(CMD_29XXX_WRITE);
    }
    writeBus(address, byte);
}

void FlashLowLevel_WriteSector(uint32_t address, const uint8_t* data) {
    if (isModxo()) {
        Modxo_writeSector(address, data);
    }
}

void FlashLowLevel_EraseSector(uint32_t address) {
    if (isModxo()) {
        Modxo_eraseSector(address);
    } else if (is28xxx) {
        eraseBlock28xxx(address); // They have no smaller sectors
    } else {
        startErase29xxx();
        writeBus(address, CMD_29XXX_ERASE_SECTOR);
    }
}

void FlashLowLevel_EraseBlock(uint32_t address) {
    if (isModxo()) {
        return; // Only has sectors
    }
    if (is28xxx) {
        eraseBlock28xxx(address);
    } else {
        startErase29xxx();
        writeBus(address, CMD_29XXX_ERASE_BLOCK);
    }
}

void FlashLowLevel_EraseChip(void) {
    if (is28xxx || isModxo()) {
        return; // They have no such command
    }
    if (isByteMode) {
        return; // Only the Xenium needs this mode. Never erase XeniumOS and its recovery.
    }
    startErase29xxx();
    writeBus(0x5555, CMD_29XXX_ERASE_CHIP);
}
