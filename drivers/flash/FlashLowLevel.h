/*
 * FlashLowLevel.h
 *
 *  Created on: Oct 18, 2016
 *      Author: cromwelldev
 */

#ifndef FLASHLOWLEVEL_H_
#define FLASHLOWLEVEL_H_

#include "FlashHelpers.h"

void                        FlashLowLevel_Init(void);
bool                        FlashLowLevel_ReadDevice(void);
bool                        FlashLowLevel_DeviceIsBusy(void);
void                        FlashLowLevel_InititiateSectorErase(unsigned int addr); // 4KB
void                        FlashLowLevel_InititiateBlockErase(unsigned int addr);  // 64KB
void                        FlashLowLevel_InititiateChipErase(void);
void                        FlashLowLevel_WriteByte(unsigned char byte, unsigned int addr);

#ifdef FAKE_FLASH // pc_tools/tests has its own chip
unsigned char FlashLowLevel_ReadByte(unsigned int addr);
void          FlashLowLevel_BusWrite(unsigned int addr, unsigned char val);
#else
static inline unsigned char FlashLowLevel_ReadByte(unsigned int addr) {
    return flashDevice.m_pbMemoryMappedStartAddress[addr];
}

static inline void FlashLowLevel_BusWrite(unsigned int addr, unsigned char val) {
    flashDevice.m_pbMemoryMappedStartAddress[addr] = val;
}
#endif

#endif /* FLASHLOWLEVEL_H_ */
