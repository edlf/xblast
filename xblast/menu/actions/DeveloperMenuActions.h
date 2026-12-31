// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef _DEVELOPERMENUACTIONS_H_
#define _DEVELOPERMENUACTIONS_H_

void LPCIOWrite(void* ignored);
void LPCIORead(void* ignored);

void SMBusRead(void* ignored);

void GPIORead(void* ignored);

void settingsPrintData(void* ignored);

void printBiosIdentifier(void* ignored);

void printUserBanks(void* ignored);

void printFreeStacks(void* ignored); // Of the threads

#endif
