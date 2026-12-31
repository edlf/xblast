// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef _NETWORKMENUACTIONS_H_
#define _NETWORKMENUACTIONS_H_
#include <stdbool.h>
#include <stdint.h>

void toggleNetwork(void* itemStr);
void toggleUseDHCP(void* itemStr);
void toggleIPConflictCheck(void* itemStr);
void editStaticIP(void* itemStr);
void editStaticMask(void* itemStr);
void editStaticGateway(void* itemStr);
void editStaticDNS1(void* itemStr);
void editStaticDNS2(void* itemStr);

// Returns false if the text isn't an address like 192.168.0.1, "address" doesn't change then.
bool readIPAddress(uint8_t address[4], const char* text);

#endif
