// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * I2C-related code
 * AG 2002-07-27
 */

#include "2bload.h"
#include "drivers/pci/i2cRegisters.h"
#include "lib/time/timeManagement.h"
#include <stdbool.h>

#define I2C_TRIES 400

static bool isTimeout(uint32_t startTicks) {
    return IoInputDword(TIMER_PORT) - startTicks > I2C_TIMEOUT_MS * TIMER_TICKS_PER_MS;
}

// Writes a register of a device: the register is in the high byte, and its value in the low one
int I2CTransmitWord(uint8_t address, uint16_t registerAndValue) {
    uint32_t start = IoInputDword(TIMER_PORT);

    // Franz's spin while bus busy with any master traffic
    while (IoInputWord(I2C_STATUS) & I2C_STATUS_BUS_BUSY) {
        if (isTimeout(start)) {
            return ERR_I2C_ERROR_TIMEOUT;
        }
    }

    for (int i = 0; i < I2C_TRIES; i++) {
        uint8_t status;

        IoOutputByte(I2C_ADDRESS, address << 1);
        IoOutputByte(I2C_REGISTER, registerAndValue >> 8);
        IoOutputByte(I2C_DATA, registerAndValue & 0xff);
        IoOutputWord(I2C_STATUS, 0xffff); // clear down all preexisting errors
        IoOutputByte(I2C_CONTROL, I2C_CONTROL_WRITE | I2C_CONTROL_START | I2C_CONTROL_BYTE);

        start = IoInputDword(TIMER_PORT);
        while (((status = IoInputByte(I2C_STATUS)) & I2C_STATUS_ENDED) == 0) {
            if (isTimeout(start)) {
                return ERR_I2C_ERROR_TIMEOUT;
            }
        }
        if (status & I2C_STATUS_DONE) {
            return ERR_SUCCESS;
        }
    }
    return ERR_I2C_ERROR_BUS;
}
