// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef _XBLASTSCRIPTENGINE_H_
#define _XBLASTSCRIPTENGINE_H_

#include <stdint.h>

void runScript(const uint8_t* file, uint32_t fileSize, int paramCount, const int* param);
int  trimScript(uint8_t** file, uint32_t fileSize);

#endif // _XBLASTSCRIPTENGINE_H_
