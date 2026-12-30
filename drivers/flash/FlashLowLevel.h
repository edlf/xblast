// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * FlashLowLevel.h
 *
 *  Created on: Oct 18, 2016
 *      Author: cromwelldev
 */

#ifndef FLASHLOWLEVEL_H_
#define FLASHLOWLEVEL_H_

#include "FlashHelpers.h"
#include "memory_layout.h"

void FlashLowLevel_Init(void);
void FlashLowLevel_SetByteMode(bool enable); // For the chip of the Xenium. Off after FlashLowLevel_Init().

// Finds out which chip it is, and fills flashDevice. Returns false for an unknown or a write protected one.
bool FlashLowLevel_ReadDevice(void);

// Leaves the ID or a failed command, so the flash can be read again
void FlashLowLevel_Reset(void);

// These only start it. Call FlashLowLevel_DeviceIsBusy() until it returns false.
void FlashLowLevel_EraseSector(uint32_t address); // 4KB, or 64KB if the chip has no small sectors
void FlashLowLevel_EraseBlock(uint32_t address);  // 64KB
void FlashLowLevel_EraseChip(void);
void FlashLowLevel_WriteByte(uint32_t address, uint8_t byte);          // Can only clear bits, an erase sets all of them
void FlashLowLevel_WriteSector(uint32_t address, const uint8_t* data); // Same, 4KB. FLASH_MODXO needs this one, the others only have WriteByte.
bool FlashLowLevel_DeviceIsBusy(void);

#ifdef FAKE_FLASH // pc_tools/tests has its own chip
uint8_t FlashLowLevel_ReadByte(uint32_t address);
void    FlashLowLevel_BusWrite(uint32_t address, uint8_t byte);
#else
static inline uint8_t FlashLowLevel_ReadByte(uint32_t address) {
    return ((volatile uint8_t*)LPC_FLASH_ADDRESS)[address];
}

static inline void FlashLowLevel_BusWrite(uint32_t address, uint8_t byte) {
    ((volatile uint8_t*)LPC_FLASH_ADDRESS)[address] = byte;
}
#endif

#endif /* FLASHLOWLEVEL_H_ */
