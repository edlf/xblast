// SPDX-License-Identifier: GPL-2.0-or-later

#include "fakes.h"
#include "ioports.h"
#include "tests.h"

static uint8_t readPort(uint16_t port);
static void    writePort(uint16_t port, uint8_t value);

// The makefile hides everything defined here from the other tests
#define IoInputByte(port)         readPort(port)
#define IoOutputByte(port, value) writePort(port, value)
#include "xblast/modchip/ModchipControl.c"
#include "xblast/scriptEngine/functionsAccessor.c"

// In the register of the pins
#define CHIP_SELECT 0x40 // GPO2
#define CLOCK       0x20 // GPO1
#define DATA_OUT    0x10 // GPO0
#define DATA_IN     0x08 // GPI1

#define COMMAND 0x35

// Gets a command, then replies with two bytes. The highest bit of a byte comes first.
// It reads a bit when the clock rises, and shows the next one of its own when it falls.
static struct {
    uint8_t  pins;
    uint8_t  reply[3]; // The first one is sent during the command
    uint32_t received;
    int      receivedCount, sentCount; // In bits
} device;

static uint8_t readPort(uint16_t port) {
    const uint8_t byte = device.sentCount < 24 ? device.reply[device.sentCount / 8] : 0;
    const bool    bit  = (byte >> (7 - device.sentCount % 8)) & 1;

    CHECK(port == XBLAST_IO);
    return device.pins | (bit ? DATA_IN : 0);
}

static void writePort(uint16_t port, uint8_t value) {
    const uint8_t changed = device.pins ^ value;

    CHECK(port == XBLAST_IO);
    device.pins = value;
    if (value & CHIP_SELECT) {
        return;
    }

    if (changed & CHIP_SELECT) {
        device.received      = 0;
        device.receivedCount = 0;
        device.sentCount     = 0;
    } else if (changed & value & CLOCK) {
        device.received = device.received << 1 | ((value & DATA_OUT) != 0);
        device.receivedCount++;
    } else if (changed & CLOCK) {
        device.sentCount = device.receivedCount;
    }
}

void testSpi(void) {
    startTest("Scripts: SPI device");
    resetXbox(MODCHIP_ID_V1, false);
    gpoFunction(0xF, 4); // Not selected

    for (int value = 0; value <= 0xFF; value++) {
        device.reply[1] = value;
        device.reply[2] = ~value;

        gpoFunction(4, 0);
        SPIWrite(COMMAND);
        CHECK(device.receivedCount == 8 && device.received == COMMAND);
        CHECK(SPIRead() == value);
        CHECK(SPIRead() == 0xFF - value);
        CHECK(device.receivedCount == 24);
        gpoFunction(4, 4);
    }
}
