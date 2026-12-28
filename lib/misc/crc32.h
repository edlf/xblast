/*
 * crc32.h
 *
 *  Created on: Dec 9, 2016
 *      Author: cromwelldev
 */

#ifndef CRC32_H_
#define CRC32_H_

unsigned int crc32buf(unsigned char *buf, int len);

// One byte at a time. Starts with 0xFFFFFFFF.
unsigned int crc32update(unsigned int state, unsigned char octet);

#endif /* CRC32_H_ */
