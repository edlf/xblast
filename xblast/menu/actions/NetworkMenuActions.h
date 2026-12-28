// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef _NETWORKMENUACTIONS_H_
#define _NETWORKMENUACTIONS_H_
#include <stdbool.h>
#include <stdint.h>

void     toggleUseDHCP(void* itemStr);
void     editStaticIP(void* itemStr);
void     editStaticMask(void* itemStr);
void     editStaticGateway(void* itemStr);
void     editStaticDNS1(void* itemStr);
void     editStaticDNS2(void* itemStr);


uint16_t myAtoi(char* str);
bool     assertCorrectIPString(uint8_t* out, char* in);

#endif
