// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * The System Management Controller: a PIC that handles the power, the fan, the front LED and the DVD tray.
 * See https://xboxdevwiki.net/PIC
 */

#ifndef DRIVERS_PCI_SMC_H_
#define DRIVERS_PCI_SMC_H_

#ifndef __ASSEMBLER__
#include <stdbool.h>
#include <stdint.h>
#endif

#define SMC_ADDRESS 0x10 // On the I2C bus

#define SMC_REG_VERSION          0x01 // One character per read. Write 0 to start again from the first one.
#define SMC_REG_POWER            0x02
#define SMC_REG_TRAY_STATE       0x03
#define SMC_REG_AV_PACK          0x04
#define SMC_REG_FAN_MODE         0x05
#define SMC_REG_FAN_SPEED        0x06 // From 0 to 50
#define SMC_REG_LED_MODE         0x07
#define SMC_REG_LED_SEQUENCE     0x08 // 4 steps, red in the upper half and green in the lower half
#define SMC_REG_BOARD_TEMP       0x0A
#define SMC_REG_AUDIO            0x0B // 0 allows audio, according to Cromwell. The Xbox kernel writes 1 before the power goes off.
#define SMC_REG_TRAY             0x0C
#define SMC_REG_RESPONSE         0x0D // Our answer to an event
#define SMC_REG_FAN_READBACK     0x10
#define SMC_REG_INTERRUPT_REASON 0x11 // SMC_EVENT_ bits
#define SMC_REG_RAM_RESULT_2     0x12 // Only the X-codes use these two, to tell that the RAM is good
#define SMC_REG_RAM_RESULT_1     0x13
#define SMC_REG_RESET_ON_EJECT   0x19
#define SMC_REG_INTERRUPT_ENABLE 0x1A // Can't be disabled again
#define SMC_REG_SCRATCH          0x1B // Tells the Xbox kernel what to do, it's kept during a reset
#define SMC_REG_CHALLENGE        0x1C // 4 random bytes, up to 0x1F. Without the right answer, the SMC resets the Xbox.
#define SMC_REG_CHALLENGE_ANSWER 0x20 // 2 bytes, this one has to be written first

// SMC_REG_POWER
#define SMC_POWER_RESET 0x01
#define SMC_POWER_CYCLE 0x40 // Off and on again
#define SMC_POWER_OFF   0x80

// SMC_REG_FAN_MODE and SMC_REG_LED_MODE
#define SMC_MODE_CUSTOM 1

// SMC_REG_TRAY
#define SMC_TRAY_EJECT 0
#define SMC_TRAY_CLOSE 1

// SMC_REG_INTERRUPT_REASON
#define SMC_EVENT_POWER_BUTTON       0x01
#define SMC_EVENT_TRAY_CLOSED        0x02
#define SMC_EVENT_TRAY_OPENING       0x04
#define SMC_EVENT_AV_CABLE_CONNECTED 0x08
#define SMC_EVENT_AV_CABLE_REMOVED   0x10
#define SMC_EVENT_EJECT_BUTTON       0x20
#define SMC_EVENT_TRAY_CLOSING       0x40

// SMC_REG_RESPONSE. After the power button, the SMC cuts the power after about 1 s without an answer, 5 s after
// "seen", or at once after "ready". Measured by OXOS on a 1.4: https://github.com/kooscode/oxos
#define SMC_RESPONSE_POWER_OFF_READY   1
#define SMC_RESPONSE_POWER_BUTTON_SEEN 2
#define SMC_RESPONSE_TRAY_SEEN         4

// SMC_REG_RESET_ON_EJECT
#define SMC_RESET_ON_EJECT_DISABLED 1

// SMC_REG_SCRATCH
#define SMC_SCRATCH_SKIP_ANIMATION 0x04
#define SMC_SCRATCH_RUN_DASHBOARD  0x08 // Even if there is a disc
#define SMC_SCRATCH_SAFE_MODE      0x20 // From PrometheOS. The BIOS that starts next has to support it, the stock one doesn't.

#ifndef __ASSEMBLER__

// For any device on the bus. They are in i2cio.c. The 2BL has its own i2cWriteByte(), and can't read.
int               i2cReadByte(const uint8_t address, const uint8_t deviceRegister); // The byte, or ERR_I2C_ERROR_BUS for any error
int               i2cWriteByte(const uint8_t address, const uint8_t deviceRegister, const uint8_t value);

static inline int smcWrite(const uint8_t smcRegister, const uint8_t value) {
    return i2cWriteByte(SMC_ADDRESS, smcRegister, value);
}

// Returns the byte, or ERR_I2C_ERROR_BUS for any error
static inline int smcRead(const uint8_t smcRegister) {
    return i2cReadByte(SMC_ADDRESS, smcRegister);
}

// Returns false if it can't be read, and leaves the value as it was
bool smcTryRead(const uint8_t smcRegister, uint8_t* value);

#endif // __ASSEMBLER__

#endif /* DRIVERS_PCI_SMC_H_ */
