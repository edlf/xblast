/*
 * I2C-related code
 * AG 2002-07-27
 */

/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#include "2bload.h"
#include <stdbool.h>

uint8_t *BufferIN;
int      BufferINlen;
uint8_t *BufferOUT;

// ----------------------------  I2C -----------------------------------------------------------

// The same limit as in drivers/pci/i2cio.c. The timer counts at 3.58 MHz.
#define I2C_TIMEOUT_TICKS (50 * 3580)

static bool isTimeout(uint32_t start) {
    return IoInputDword(0x8008) - start > I2C_TIMEOUT_TICKS;
}

// transmit a word, no returned data from I2C device

int I2CTransmitWord(uint8_t bPicAddressI2cFormat, uint16_t wDataToWrite) {
    int      nRetriesToLive = 400;
    uint32_t start          = IoInputDword(0x8008);

    // Franz's spin while bus busy with any master traffic
    while (IoInputWord(I2C_IO_BASE + 0) & 0x0800) {
        if (isTimeout(start)) {
            return ERR_I2C_ERROR_TIMEOUT;
        }
    }

    while (nRetriesToLive--) {
        IoOutputByte(I2C_IO_BASE + 4, (bPicAddressI2cFormat << 1) | 0);

        IoOutputByte(I2C_IO_BASE + 8, (uint8_t)(wDataToWrite >> 8));
        IoOutputByte(I2C_IO_BASE + 6, (uint8_t)wDataToWrite);
        IoOutputWord(I2C_IO_BASE + 0, 0xffff); // clear down all preexisting errors
        IoOutputByte(I2C_IO_BASE + 2, 0x1a);

        {
            uint8_t b;

            start = IoInputDword(0x8008);
            while (((b = IoInputByte(I2C_IO_BASE + 0)) & 0x36) == 0) {
                if (isTimeout(start)) {
                    return ERR_I2C_ERROR_TIMEOUT;
                }
            }

            if (b & 0x10) {
                return ERR_SUCCESS;
            }
        }
    }
    return ERR_I2C_ERROR_BUS;
}
