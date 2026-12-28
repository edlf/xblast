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

void FlashLowLevel_Init(void);
void FlashLowLevel_SetByteMode(bool enable); // For the chip of the Xenium. Off after FlashLowLevel_Init().
bool FlashLowLevel_ReadDevice(void);
bool FlashLowLevel_DeviceIsBusy(void);
void FlashLowLevel_InititiateSectorErase(uint32_t addr); // 4KB
void FlashLowLevel_InititiateBlockErase(uint32_t addr);  // 64KB
void FlashLowLevel_InititiateChipErase(void);
void FlashLowLevel_WriteByte(uint8_t byte, uint32_t addr);

#ifdef FAKE_FLASH // pc_tools/tests has its own chip
uint8_t FlashLowLevel_ReadByte(uint32_t addr);
void    FlashLowLevel_BusWrite(uint32_t addr, uint8_t val);
#else
static inline uint8_t FlashLowLevel_ReadByte(uint32_t addr) {
    return flashDevice.m_pbMemoryMappedStartAddress[addr];
}

static inline void FlashLowLevel_BusWrite(uint32_t addr, uint8_t val) {
    flashDevice.m_pbMemoryMappedStartAddress[addr] = val;
}
#endif

#endif /* FLASHLOWLEVEL_H_ */
