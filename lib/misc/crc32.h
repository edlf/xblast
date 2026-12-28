// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * crc32.h
 *
 *  Created on: Dec 9, 2016
 *      Author: cromwelldev
 */

#ifndef CRC32_H_
#define CRC32_H_

#include <stdint.h>

// The usual CRC32 is the inverse of this result (~). Our settings in flash are saved without inverting it.
uint32_t crc32buf(const uint8_t* buf, uint32_t len);

// One byte at a time. Starts with 0xFFFFFFFF.
uint32_t crc32update(uint32_t state, uint8_t octet);

#endif /* CRC32_H_ */
