// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef _EEPROMEDITMENUACTIONS_H_
#define _EEPROMEDITMENUACTIONS_H_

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

// Into editeeprom, encrypted for this console. Returns true if it worked. Verbose shows the result.
bool loadEEPROMImage(const uint8_t* image, uint32_t size, bool verbose);

#endif
