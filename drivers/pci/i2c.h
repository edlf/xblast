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
#ifndef __ASSEMBLER__
#include <stdbool.h>
#include <stdint.h>
#endif

// Addresses on the bus. The one of the SMC is in smc.h.
#define CONEXANT_ADDRESS    0x45
#define TEMP_SENSOR_ADDRESS 0x4C // Not on 1.6
#define EEPROM_ADDRESS      0x54
#define FOCUS_ADDRESS       0x6A
#define XCALIBUR_ADDRESS    0x70

#ifndef __ASSEMBLER__

// Error codes, all have b31 set

enum {
    ERR_SUCCESS           = 0,          // completed without error
    ERR_I2C_ERROR_TIMEOUT = 0x80000001, // I2C action failed because it did not complete in a reasonable time
    ERR_I2C_ERROR_BUS     = 0x80000002, // I2C action failed due to non retryable bus error
};

// The size is 1, 2 or 4 bytes. They return one of the error codes above.
// For a single byte there are also i2cReadByte() and i2cWriteByte(), in smc.h.
int     i2cWrite(const uint8_t address, const uint8_t deviceRegister, const uint8_t size, const uint32_t data);
int     i2cRead(const uint8_t address, const uint8_t deviceRegister, const uint8_t size, uint32_t* data);

void    smcSetLED(const uint8_t sequence);
bool    getBoardTemperature(int* temperature);
bool    getCPUTemperature(int* temperature);
void    smcRebootQuick(void);
void    smcRebootSlow(void);
void    smcPowerOff(void);
void    smcPowerOffIfRequested(void);
uint8_t smcGetFanSpeed(void);
void    smcSetFanSpeed(uint8_t speed);
uint8_t detectMotherboardRevision(void);
void    smcSkipBootAnimation(bool skip);
void    smcSetSafeMode(bool isSafeMode);

#endif // __ASSEMBLER__

#endif /* INCLUDE_I2C_H_ */
