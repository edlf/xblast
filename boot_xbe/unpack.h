// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef BOOT_XBE_UNPACK_H_
#define BOOT_XBE_UNPACK_H_

#include <stdint.h>

// "in" is output/obj/c.lzma, see the main Makefile. Returns the size of the result, 0 if it's damaged or longer than outMax.
uint32_t unpackLZMA(const uint8_t* in, uint32_t inSize, uint8_t* out, uint32_t outMax);

#endif /* BOOT_XBE_UNPACK_H_ */
