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
#include "sha1.h"
#include <stdint.h>

// Each EEPROM version has another key
void hashWithEEPROMKey(EEPROM_EncryptVersion version, const uint8_t* data, uint32_t size, uint8_t result[SHA1HashSize]);
// Two texts, one after the other. The key can have up to SHA1BlockSize bytes.
void hashWithKey(const uint8_t* key, uint32_t keySize, const uint8_t* first, uint32_t firstSize, const uint8_t* second, uint32_t secondSize,
                 uint8_t result[SHA1HashSize]);

#endif /* DRIVERS_IDE_BOOTHDDKEY_H_ */
