// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * FlashUi.h
 *
 *  Created on: Dec 12, 2016
 *      Author: cromwelldev
 */

#ifndef FLASHUI_H_
#define FLASHUI_H_

#include "ModchipRegisters.h"
#include <stdbool.h>
#include <stdint.h>

void FlashFileFromBuffer(const uint8_t* fileBuf, uint32_t fileSize, bool askConfirm);
void EraseUserBank(FlashBank bank);
void BootShowFlashDevice(void);
bool SaveXBlastOSSettings(void);


#endif /* FLASHUI_H_ */
