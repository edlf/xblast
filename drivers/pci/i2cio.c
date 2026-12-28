/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#include "BootIde.h"
#include "BootInterrupts.h"
#include "consts.h"
#include "i2c.h"
#include "ioports.h"
#include "lib/time/timeManagement.h"
#include "string.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/PowerManagement.h"

// A transfer takes about 1 ms, and the SMBus standard lets a slow device stretch it by 25 ms
#define I2C_TIMEOUT_TICKS (50 * 3580)

// Counts at 3.58 MHz. getUS() uses floats, better avoided here because this also runs in an interrupt.
static uint32_t getTicks(void) {
    return IoInputDword(0x8008);
}

// Returns false if other traffic keeps the bus busy for too long
static bool waitWhileBusy(void) {
    const uint32_t start = getTicks();

    while (IoInputWord(I2C_IO_BASE + 0) & 0x0800) {
        if (getTicks() - start > I2C_TIMEOUT_TICKS) {
            return false;
        }
    }
    return true;
}

// Returns the bits that tell how the transfer ended, or 0 if it didn't
static uint8_t waitForEnd(void) {
    const uint32_t start = getTicks();
    uint8_t        status;

    while ((status = IoInputByte(I2C_IO_BASE + 0) & 0x36) == 0) {
        if (getTicks() - start > I2C_TIMEOUT_TICKS) {
            return 0;
        }
    }
    return status;
}

/*
    WriteToSMBus()    by Lehner Franz (franz@caos.at)
    ReadfromSMBus() by Lehner Franz (franz@caos.at)
*/

int WriteToSMBus(const uint8_t Address, const uint8_t bRegister, const uint8_t Size, const uint32_t Data_to_smbus) {
    int nRetriesToLive = 50;

    if (waitWhileBusy() == false) {
        return ERR_I2C_ERROR_TIMEOUT;
    }

    while (nRetriesToLive--) {

        uint8_t  b;
        uint32_t temp;

        IoOutputByte(I2C_IO_BASE + 4, (Address << 1) | 0);
        IoOutputByte(I2C_IO_BASE + 8, bRegister);

        switch (Size) {
        case 4:
            IoOutputByte(I2C_IO_BASE + 9, Data_to_smbus & 0xff);
            IoOutputByte(I2C_IO_BASE + 9, (Data_to_smbus >> 8) & 0xff);
            IoOutputByte(I2C_IO_BASE + 9, (Data_to_smbus >> 16) & 0xff);
            IoOutputByte(I2C_IO_BASE + 9, (Data_to_smbus >> 24) & 0xff);
            IoOutputWord(I2C_IO_BASE + 6, 4);
            break;
        case 2:
            IoOutputWord(I2C_IO_BASE + 6, Data_to_smbus & 0xffff);
            break;
        default: // 1
            IoOutputWord(I2C_IO_BASE + 6, Data_to_smbus & 0xff);
            break;
        }


        temp = IoInputWord(I2C_IO_BASE + 0);
        IoOutputWord(I2C_IO_BASE + 0, temp); // clear down all preexisting errors

        switch (Size) {
        case 4:
            IoOutputByte(I2C_IO_BASE + 2, 0x1d); // unsigned int modus
            break;
        case 2:
            IoOutputByte(I2C_IO_BASE + 2, 0x1b); // unsigned short modus
            break;
        default:                                 // 1
            IoOutputByte(I2C_IO_BASE + 2, 0x1a); // unsigned char modus
            break;
        }

        b = waitForEnd();
        if (b == 0) {
            return ERR_I2C_ERROR_TIMEOUT;
        }

        if ((b & 0x10) != 0) {
            return ERR_SUCCESS;
        }

        wait_us_blocking(1);
    }

    return ERR_I2C_ERROR_BUS;
}

int ReadfromSMBus(const uint8_t Address, const uint8_t bRegister, const uint8_t Size, uint32_t* Data_to_smbus) {
    int nRetriesToLive = 50;

    if (waitWhileBusy() == false) {
        return ERR_I2C_ERROR_TIMEOUT;
    }

    while (nRetriesToLive--) {
        uint8_t b;
        int     temp;

        IoOutputByte(I2C_IO_BASE + 4, (Address << 1) | 1);
        IoOutputByte(I2C_IO_BASE + 8, bRegister);

        temp = IoInputWord(I2C_IO_BASE + 0);
        IoOutputWord(I2C_IO_BASE + 0, temp); // clear down all preexisting errors

        switch (Size) {
        case 4:
            IoOutputByte(I2C_IO_BASE + 2, 0x0d); // unsigned int modus ?
            break;
        case 2:
            IoOutputByte(I2C_IO_BASE + 2, 0x0b); // unsigned short modus
            break;
        default:
            IoOutputByte(I2C_IO_BASE + 2, 0x0a); // unsigned char
            break;
        }

        b = waitForEnd();
        if (b == 0) {
            return ERR_I2C_ERROR_TIMEOUT;
        }

        if (b & 0x10) {
            switch (Size) {
            case 4:
                IoInputByte(I2C_IO_BASE + 6); // Byte count
                *Data_to_smbus = IoInputByte(I2C_IO_BASE + 9);
                *Data_to_smbus |= IoInputByte(I2C_IO_BASE + 9) << 8;
                *Data_to_smbus |= IoInputByte(I2C_IO_BASE + 9) << 16;
                *Data_to_smbus |= (uint32_t)IoInputByte(I2C_IO_BASE + 9) << 24;
                break;
            case 2:
                *Data_to_smbus = IoInputWord(I2C_IO_BASE + 6);
                break;
            default:
                *Data_to_smbus = IoInputByte(I2C_IO_BASE + 6);
                break;
            }


            return ERR_SUCCESS;
        }
    }

    return ERR_I2C_ERROR_BUS;
}

/* ************************************************************************************************************* */


/* --------------------- Normal 8 bit operations -------------------------- */


// Returns the byte, or ERR_I2C_ERROR_BUS for any error
int I2CTransmitByteGetReturn(const uint8_t bPicAddressI2cFormat, const uint8_t bDataToWrite) {
    uint32_t temp;
    if (ReadfromSMBus(bPicAddressI2cFormat, bDataToWrite, 1, &temp) != ERR_SUCCESS) {
        return ERR_I2C_ERROR_BUS;
    }
    return temp;
}

// transmit a word, no returned data from I2C device
int I2CTransmitWord(const uint8_t bPicAddressI2cFormat, const uint16_t wDataToWrite) {
    return WriteToSMBus(bPicAddressI2cFormat, (wDataToWrite >> 8) & 0xff, 1, (wDataToWrite & 0xff));
}

int I2CWriteBytetoRegister(const uint8_t bPicAddressI2cFormat, const uint8_t bRegister, const uint8_t wDataToWrite) {
    return WriteToSMBus(bPicAddressI2cFormat, bRegister, 1, (wDataToWrite & 0xff));
}

// ----------------------------  PIC challenge/response -----------------------------------------------------------

bool smcTryRead(const uint8_t smcRegister, uint8_t* value) {
    uint32_t data;

    if (ReadfromSMBus(SMC_ADDRESS, smcRegister, 1, &data) != ERR_SUCCESS) {
        return false;
    }
    *value = data;
    return true;
}

int I2cSetFrontpanelLed(const uint8_t b) {
    smcWrite(SMC_REG_LED_SEQUENCE, b); // sequencing thanks to Jarin the Penguin!
    smcWrite(SMC_REG_LED_MODE, SMC_MODE_CUSTOM);


    return ERR_SUCCESS;
}

// Returns false if it can't be read
bool I2CGetBoardTemperature(int* temperature) {
    uint8_t value;

    if (!smcTryRead(SMC_REG_BOARD_TEMP, &value)) {
        return false;
    }
    if (getMotherboardRevision() == XboxMotherboardRevision_1_6) {
        value = value * 4 / 5; // Might be unnecessary.
    }
    *temperature = value;
    return true;
}

// Returns false if it can't be read
bool I2CGetCPUTemperature(int* temperature) {
    uint32_t value, sum = 0;

    if (getMotherboardRevision() != XboxMotherboardRevision_1_6) {
        if (ReadfromSMBus(TEMP_SENSOR_ADDRESS, 0x01, 1, &value) != ERR_SUCCESS) {
            return false;
        }
        *temperature = value;
        return true;
    }

    // The 1.6 gets it from the Xcalibur. It's very jumpy, so this is the average of 10 samples.
    for (int i = 0; i < 10; i++) {
        if (ReadfromSMBus(XCALIBUR_ADDRESS, 0xC1, 4, &value) != ERR_SUCCESS) {
            return false;
        }
        sum += value & 0xffff; // In 1/256 degrees
    }
    *temperature = sum / 10 / 256;
    return true;
}

// Whether the Xbox kernel shows its animation after the next reset
void smcSkipBootAnimation(const bool skip) {
    const uint8_t scratch = smcRead(SMC_REG_SCRATCH);

    smcWrite(SMC_REG_SCRATCH, skip ? scratch | SMC_SCRATCH_SKIP_ANIMATION : scratch & ~SMC_SCRATCH_SKIP_ANIMATION);
}

// The power stays on, so the hard drive keeps spinning
void I2CRebootQuick(void) {
    if (canPowerDown()) {
        smcWrite(SMC_REG_POWER, SMC_POWER_RESET);
        while (1)
            ;
    }
}


// Turns the power off and on again
void I2CRebootSlow(void) {
    if (canPowerDown()) {
        BootIdeStandby();
        smcWrite(SMC_REG_POWER, SMC_POWER_CYCLE);
        while (1)
            ;
    }
}

void I2CPowerOff(void) {
    if (canPowerDown()) {
        BootIdeStandby();
        smcWrite(SMC_REG_POWER, SMC_POWER_OFF);
        while (1)
            ;
    }
}

// The second half of the power button, see IntHandlerCSmc(). While flashing, it has to wait: the SMC gives us 5 s.
void smcPowerOffIfRequested(void) {
    if (isPowerButtonPressed && canPowerDown()) {
        BootIdeStandby();
        while (smcWrite(SMC_REG_RESPONSE, SMC_RESPONSE_POWER_OFF_READY) != ERR_SUCCESS)
            ;
        while (1)
            ;
    }
}

uint8_t I2CGetFanSpeed(void) {
    return (smcRead(SMC_REG_FAN_READBACK) << 1);
}

void I2CSetFanSpeed(const uint8_t speed) {
    smcWrite(SMC_REG_FAN_SPEED, speed >> 1); // Send new speed to PIC, divide incoming value by 2.
    wait_us_blocking(5);

    smcWrite(SMC_REG_FAN_MODE, SMC_MODE_CUSTOM); // Activate manual fan speed control
    wait_us_blocking(5);
    smcWrite(SMC_REG_FAN_SPEED, speed >> 1); // Send new speed to PIC
}


// Return coded Xbox revision. See XboxMotherboardRevision
// Thanks XBMC team for the code.
// TODO: switch case for cleaner look?
uint8_t I2CGetXboxMBRev(void) {
    uint8_t  result = XboxMotherboardRevision_UNKNOWN;
    uint32_t unused;
    uint8_t  character;
    char     ver[4] = {0};

    smcWrite(SMC_REG_VERSION, 0); // Reset ID counter.
    for (int i = 0; i < 3; i++) {
        if (smcTryRead(SMC_REG_VERSION, &character)) {
            ver[i] = character;
        }
    }

    if (!strcmp(ver, ("01D")) || !strcmp(ver, ("D01")) || !strcmp(ver, ("1D0")) || !strcmp(ver, ("0D1"))) {
        result = XboxMotherboardRevision_DEVKIT;
    } else if (!strcmp(ver, ("DBG")) || !strcmp(ver, ("B11"))) {
        result = XboxMotherboardRevision_DEBUGKIT;
    } else if (!strcmp(ver, ("P01"))) {
        result = XboxMotherboardRevision_1_0;
    } else if (!strcmp(ver, ("P05"))) {
        result = XboxMotherboardRevision_1_1;
    } else if (!strcmp(ver, ("P11")) || !strcmp(ver, ("1P1")) || !strcmp(ver, ("11P"))) {
        if (ReadfromSMBus(FOCUS_ADDRESS, 0x00, 0, &unused) == 0) {
            result = XboxMotherboardRevision_1_4;
        } else {
            result = XboxMotherboardRevision_1_2;
        }
    } else if (!strcmp(ver, ("P2L"))) {
        result = XboxMotherboardRevision_1_6;
    } else {
        result = XboxMotherboardRevision_UNKNOWN;
    }
    return result;
}
