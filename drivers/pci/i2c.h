/*
 * i2c.h
 *
 *  Created on: Sep 14, 2016
 *      Author: bennyboy
 */

#ifndef INCLUDE_I2C_H_
#define INCLUDE_I2C_H_

#include <stdbool.h>

// Error codes, all have b31 set

enum {
    ERR_SUCCESS           = 0, // completed without error

    ERR_I2C_ERROR_TIMEOUT = 0x80000001, // I2C action failed because it did not complete in a reasonable time
    ERR_I2C_ERROR_BUS     = 0x80000002, // I2C action failed due to non retryable bus error
};

int           WriteToSMBus(const unsigned char Address, const unsigned char bRegister, const unsigned char Size, const unsigned int Data_to_smbus);
int           ReadfromSMBus(const unsigned char Address, const unsigned char bRegister, const unsigned char Size, unsigned int *Data_to_smbus);
int           I2CTransmitByteGetReturn(const unsigned char bPicAddressI2cFormat, const unsigned char bDataToWrite);
int           I2CTransmitWord(const unsigned char bPicAddressI2cFormat, const unsigned short wDataToWrite);
int           I2CWriteBytetoRegister(const unsigned char bPicAddressI2cFormat, const unsigned char bRegister, const unsigned char wDataToWrite);

int           I2cSetFrontpanelLed(unsigned char b);
bool          I2CGetBoardTemperature(int *temperature);
bool          I2CGetCPUTemperature(int *temperature);
void          I2CRebootQuick(void);
void          I2CRebootSlow(void);
void          I2CPowerOff(void);
unsigned char I2CGetFanSpeed(void);
void          I2CSetFanSpeed(unsigned char speed);
unsigned char I2CGetXboxMBRev(void);


#endif /* INCLUDE_I2C_H_ */
