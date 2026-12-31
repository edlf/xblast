// SPDX-License-Identifier: GPL-2.0-or-later

#include "BootIde.h"
#include "BootInterrupts.h"
#include "i2c.h"
#include "i2cRegisters.h"
#include "ioports.h"
#include "lib/time/timeManagement.h"
#include "string.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/PowerManagement.h"

#define I2C_TRIES 50

// Not with getMS(), which doesn't change during an interrupt. This also runs in one.
static bool isTimeout(uint32_t startTicks) {
    return IoInputDword(TIMER_PORT) - startTicks > I2C_TIMEOUT_MS * TIMER_TICKS_PER_MS;
}

// Returns false if other traffic keeps the bus busy for too long
static bool waitWhileBusy(void) {
    const uint32_t start = IoInputDword(TIMER_PORT);

    while (IoInputWord(I2C_STATUS) & I2C_STATUS_BUS_BUSY) {
        if (isTimeout(start)) {
            return false;
        }
    }
    return true;
}

// The address, the register and the data are already set. ERR_I2C_ERROR_BUS is worth another try.
static int runTransfer(uint8_t control) {
    uint32_t start;
    uint8_t  status;

    IoOutputWord(I2C_STATUS, IoInputWord(I2C_STATUS)); // Clears what's left of the previous one
    IoOutputByte(I2C_CONTROL, I2C_CONTROL_START | control);

    start = IoInputDword(TIMER_PORT);
    do {
        status = IoInputByte(I2C_STATUS);
        if (status & I2C_STATUS_DONE) {
            return ERR_SUCCESS;
        }
        if (status & I2C_STATUS_ENDED) {
            return ERR_I2C_ERROR_BUS;
        }
    } while (isTimeout(start) == false);
    return ERR_I2C_ERROR_TIMEOUT;
}

static uint8_t getTransferType(uint8_t size) {
    switch (size) {
    case 4:
        return I2C_CONTROL_BLOCK;
    case 2:
        return I2C_CONTROL_WORD;
    default:
        return I2C_CONTROL_BYTE;
    }
}

// The interrupt of the SMC uses the bus too. In the middle of a transfer, both would get wrong answers: a 1.6 can then look
// like it has another video encoder, and there's no picture. The interrupt controller keeps it until unlockBus().
static uint8_t lockBus(void) {
    const uint8_t mask = IoInputByte(PIC2_DATA);

    IoOutputByte(PIC2_DATA, mask | 1 << (IRQ_SMC - 8));
    return mask;
}

static void unlockBus(uint8_t mask) {
    IoOutputByte(PIC2_DATA, mask);
}

/*
    writeRegister() and readRegister() by Lehner Franz (franz@caos.at)
*/

static int writeRegister(const uint8_t address, const uint8_t deviceRegister, const uint8_t size, const uint32_t data) {
    if (waitWhileBusy() == false) {
        return ERR_I2C_ERROR_TIMEOUT;
    }

    for (int i = 0; i < I2C_TRIES; i++) {
        int error;

        IoOutputByte(I2C_ADDRESS, address << 1);
        IoOutputByte(I2C_REGISTER, deviceRegister);
        if (size == 4) {
            IoOutputByte(I2C_BLOCK_DATA, data);
            IoOutputByte(I2C_BLOCK_DATA, data >> 8);
            IoOutputByte(I2C_BLOCK_DATA, data >> 16);
            IoOutputByte(I2C_BLOCK_DATA, data >> 24);
            IoOutputWord(I2C_DATA, 4);
        } else {
            IoOutputWord(I2C_DATA, size == 2 ? data & 0xffff : data & 0xff);
        }

        error = runTransfer(I2C_CONTROL_WRITE | getTransferType(size));
        if (error != ERR_I2C_ERROR_BUS) {
            return error;
        }
        wait_us_blocking(1);
    }
    return ERR_I2C_ERROR_BUS;
}

static int readRegister(const uint8_t address, const uint8_t deviceRegister, const uint8_t size, uint32_t* data) {
    int error = ERR_I2C_ERROR_BUS;

    if (waitWhileBusy() == false) {
        return ERR_I2C_ERROR_TIMEOUT;
    }

    for (int i = 0; i < I2C_TRIES && error == ERR_I2C_ERROR_BUS; i++) {
        IoOutputByte(I2C_ADDRESS, address << 1 | I2C_ADDRESS_READ);
        IoOutputByte(I2C_REGISTER, deviceRegister);
        error = runTransfer(getTransferType(size));
    }
    if (error != ERR_SUCCESS) {
        return error;
    }

    switch (size) {
    case 4:
        IoInputByte(I2C_DATA); // Number of bytes
        *data = IoInputByte(I2C_BLOCK_DATA);
        *data |= IoInputByte(I2C_BLOCK_DATA) << 8;
        *data |= IoInputByte(I2C_BLOCK_DATA) << 16;
        *data |= (uint32_t)IoInputByte(I2C_BLOCK_DATA) << 24;
        break;
    case 2:
        *data = IoInputWord(I2C_DATA);
        break;
    default:
        *data = IoInputByte(I2C_DATA);
        break;
    }
    return ERR_SUCCESS;
}

int i2cWrite(const uint8_t address, const uint8_t deviceRegister, const uint8_t size, const uint32_t data) {
    const uint8_t mask  = lockBus();
    const int     error = writeRegister(address, deviceRegister, size, data);

    unlockBus(mask);
    return error;
}

int i2cRead(const uint8_t address, const uint8_t deviceRegister, const uint8_t size, uint32_t* data) {
    const uint8_t mask  = lockBus();
    const int     error = readRegister(address, deviceRegister, size, data);

    unlockBus(mask);
    return error;
}

// Returns the byte, or ERR_I2C_ERROR_BUS for any error
int i2cReadByte(const uint8_t address, const uint8_t deviceRegister) {
    uint32_t value;

    if (i2cRead(address, deviceRegister, 1, &value) != ERR_SUCCESS) {
        return ERR_I2C_ERROR_BUS;
    }
    return value;
}

int i2cWriteByte(const uint8_t address, const uint8_t deviceRegister, const uint8_t value) {
    return i2cWrite(address, deviceRegister, 1, value);
}

bool smcTryRead(const uint8_t smcRegister, uint8_t* value) {
    uint32_t data;

    if (i2cRead(SMC_ADDRESS, smcRegister, 1, &data) != ERR_SUCCESS) {
        return false;
    }
    *value = data;
    return true;
}

void smcSetLED(const uint8_t sequence) {
    smcWrite(SMC_REG_LED_SEQUENCE, sequence); // sequencing thanks to Jarin the Penguin!
    smcWrite(SMC_REG_LED_MODE, SMC_MODE_CUSTOM);
}

// Returns false if it can't be read
bool getBoardTemperature(int* temperature) {
    uint8_t value;

    if (smcTryRead(SMC_REG_BOARD_TEMP, &value) == false) {
        return false;
    }

    *temperature = value;
    return true;
}

#define TEMP_SENSOR_CPU          0x01
#define XCALIBUR_CPU_TEMPERATURE 0xC1

// Returns false if it can't be read
bool getCPUTemperature(int* temperature) {
    uint32_t value, sum = 0;

    if (getMotherboardRevision() != XboxMotherboardRevision_1_6) {
        if (i2cRead(TEMP_SENSOR_ADDRESS, TEMP_SENSOR_CPU, 1, &value) != ERR_SUCCESS) {
            return false;
        }
        *temperature = value;
        return true;
    }

    // The 1.6 gets it from the Xcalibur. It's very jumpy, so this is the average of 10 samples.
    for (int i = 0; i < 10; i++) {
        if (i2cRead(XCALIBUR_ADDRESS, XCALIBUR_CPU_TEMPERATURE, 4, &value) != ERR_SUCCESS) {
            return false;
        }
        sum += value & 0xffff; // In 1/256 degrees
    }
    *temperature = sum / 10 / 256;
    return true;
}

// The other bits stay as they are
static void setScratchBit(uint8_t bit, bool isSet) {
    const uint8_t scratch = smcRead(SMC_REG_SCRATCH);

    smcWrite(SMC_REG_SCRATCH, isSet ? scratch | bit : scratch & ~bit);
}

// Whether the Xbox kernel shows its animation after the next reset
void smcSkipBootAnimation(const bool skip) {
    setScratchBit(SMC_SCRATCH_SKIP_ANIMATION, skip);
}

// For the BIOS that starts after the next reset
void smcSetSafeMode(bool isSafeMode) {
    setScratchBit(SMC_SCRATCH_SAFE_MODE, isSafeMode);
}

// The power stays on, so the hard drive keeps spinning
void smcRebootQuick(void) {
    if (canPowerDown()) {
        smcWrite(SMC_REG_POWER, SMC_POWER_RESET);
        while (1)
            ;
    }
}


// Turns the power off and on again. Unlike a reset, modchips then start from their first bank.
void smcRebootSlow(void) {
    if (canPowerDown()) {
        BootIdeStandby(); // Only parking the heads is faster, but then they can be heard when the power goes off
        smcWrite(SMC_REG_POWER, SMC_POWER_CYCLE);
        while (1)
            ;
    }
}

void smcPowerOff(void) {
    if (canPowerDown()) {
        BootIdeStandby();
        smcWrite(SMC_REG_POWER, SMC_POWER_OFF);
        while (1)
            ;
    }
}

// The second half of the power button, see handleSmcEvents(). While flashing, it has to wait: the SMC gives us 5 s.
void smcPowerOffIfRequested(void) {
    if (isPowerButtonPressed && canPowerDown()) {
        showStoppingDrive("Power off");
        BootIdeStandby();
        while (smcWrite(SMC_REG_RESPONSE, SMC_RESPONSE_POWER_OFF_READY) != ERR_SUCCESS)
            ;
        while (1)
            ;
    }
}

uint8_t smcGetFanSpeed(void) {
    return (smcRead(SMC_REG_FAN_READBACK) << 1);
}

void smcSetFanSpeed(const uint8_t speed) {
    smcWrite(SMC_REG_FAN_SPEED, speed >> 1); // Send new speed to PIC, divide incoming value by 2.
    wait_us_blocking(5);

    smcWrite(SMC_REG_FAN_MODE, SMC_MODE_CUSTOM); // Activate manual fan speed control
    wait_us_blocking(5);
    smcWrite(SMC_REG_FAN_SPEED, speed >> 1); // Send new speed to PIC
}


// Return coded Xbox revision. See XboxMotherboardRevision
// Thanks XBMC team for the code.
uint8_t detectMotherboardRevision(void) {
    static const struct {
        char    version[4];
        uint8_t revision;
    } versions[] = {
        {"01D",   XboxMotherboardRevision_DEVKIT},
        {"D01",   XboxMotherboardRevision_DEVKIT},
        {"1D0",   XboxMotherboardRevision_DEVKIT},
        {"0D1",   XboxMotherboardRevision_DEVKIT},
        {"DBG", XboxMotherboardRevision_DEBUGKIT},
        {"B11", XboxMotherboardRevision_DEBUGKIT},
        {"P01",      XboxMotherboardRevision_1_0},
        {"P05",      XboxMotherboardRevision_1_1},
        {"P11",      XboxMotherboardRevision_1_2}, // Or 1.4
        {"1P1",      XboxMotherboardRevision_1_2},
        {"11P",      XboxMotherboardRevision_1_2},
        {"P2L",      XboxMotherboardRevision_1_6},
    };
    uint8_t revision   = XboxMotherboardRevision_UNKNOWN;
    char    version[4] = {0};

    smcWrite(SMC_REG_VERSION, 0); // Start with the first character
    for (int i = 0; i < 3; i++) {
        smcTryRead(SMC_REG_VERSION, (uint8_t*)&version[i]);
    }

    for (int i = 0; i < sizeof(versions) / sizeof(versions[0]); i++) {
        if (strcmp(version, versions[i].version) == 0) {
            revision = versions[i].revision;
        }
    }
    // Same SMC, but another video encoder
    if (revision == XboxMotherboardRevision_1_2 && i2cReadByte(FOCUS_ADDRESS, 0x00) != ERR_I2C_ERROR_BUS) {
        revision = XboxMotherboardRevision_1_4;
    }
    return revision;
}
