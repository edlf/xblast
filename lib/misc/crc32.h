/*
 * crc32.h
 *
 *  Created on: Dec 9, 2016
 *      Author: cromwelldev
 */

#ifndef CRC32_H_
#define CRC32_H_

#include <stdint.h>

uint32_t crc32buf(uint8_t* buf, int len);

// One byte at a time. Starts with 0xFFFFFFFF.
uint32_t crc32update(uint32_t state, uint8_t octet);

#endif /* CRC32_H_ */
