// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * i2c.h
 *
 *  Created on: Sep 14, 2016
 *      Author: bennyboy
 */

#ifndef INCLUDE_I2C_H_
#define INCLUDE_I2C_H_

#include "smc.h"
#include <stdbool.h>
#include <stdint.h>

// Addresses on the bus. The one of the SMC is in smc.h.
#define CONEXANT_ADDRESS    0x45
#define TEMP_SENSOR_ADDRESS 0x4C // Not on 1.6
#define EEPROM_ADDRESS      0x54
#define FOCUS_ADDRESS       0x6A
#define XCALIBUR_ADDRESS    0x70

// Error codes, all have b31 set

enum {
    ERR_SUCCESS           = 0,          // completed without error
    ERR_I2C_ERROR_TIMEOUT = 0x80000001, // I2C action failed because it did not complete in a reasonable time
    ERR_I2C_ERROR_BUS     = 0x80000002, // I2C action failed due to non retryable bus error
};

// The size is 1, 2 or 4 bytes. They return one of the error codes above.
int     WriteToSMBus(const uint8_t address, const uint8_t deviceRegister, const uint8_t size, const uint32_t data);
int     ReadfromSMBus(const uint8_t address, const uint8_t deviceRegister, const uint8_t size, uint32_t* data);
int     I2CTransmitByteGetReturn(const uint8_t address, const uint8_t deviceRegister);
int     I2CTransmitWord(const uint8_t address, const uint16_t registerAndValue);
int     I2CWriteBytetoRegister(const uint8_t address, const uint8_t deviceRegister, const uint8_t value);

void    I2cSetFrontpanelLed(const uint8_t sequence);
bool    I2CGetBoardTemperature(int* temperature);
bool    I2CGetCPUTemperature(int* temperature);
void    I2CRebootQuick(void);
void    I2CRebootSlow(void);
void    I2CPowerOff(void);
void    smcPowerOffIfRequested(void);
uint8_t I2CGetFanSpeed(void);
void    I2CSetFanSpeed(uint8_t speed);
uint8_t I2CGetXboxMBRev(void);
void    smcSkipBootAnimation(bool skip);

#endif /* INCLUDE_I2C_H_ */
