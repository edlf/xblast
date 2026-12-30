// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * BootHddKey.h
 *
 *  Created on: Sep 15, 2016
 *      Author: bennyboy
 */

#ifndef DRIVERS_IDE_BOOTHDDKEY_H_
#define DRIVERS_IDE_BOOTHDDKEY_H_

#include "BootEEPROM.h"
#include <stdint.h>

void     HMAC_hdd_calculation(int version, uint8_t* HMAC_result, ...);
// key gets the 16 bytes of the EEPROM. Returns EEPROM_EncryptInvalid if it can't be decrypted.
uint32_t BootHddKeyGenerateEepromKeyData(const EEPROMDATA* eepromPtr, uint8_t* key);
int      copy_swap_trim(uint8_t* dst, uint8_t* src, int len);
void     HMAC_SHA1(uint8_t* result,
                   uint8_t* key, int key_length,
                   uint8_t* text1, int text1_length,
                   uint8_t* text2, int text2_length);

#endif /* DRIVERS_IDE_BOOTHDDKEY_H_ */
