#ifndef _EEPROMEDITMENUACTIONS_H_
#define _EEPROMEDITMENUACTIONS_H_
/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/
#include <stdbool.h>
#include <stdint.h>

void displayEditEEPROMBuffer(void* ignored);

void LastResortRecovery(void* ignored);

void bruteForceFixDisplayresult(void* ignored);

void confirmSaveToEEPROMChip(void* ignored);
void editSerialNumber(void* ignored);
void editMACAddress(void* ignored);
void editHDDKey(void* ignored);
void editOnlineKey(void* ignored);

void restoreEEPROMFromFile(void* unused);

int  updateEEPROMEditBufferFromInputBuffer(uint8_t* buffer, uint32_t size, bool verbose);

#endif
