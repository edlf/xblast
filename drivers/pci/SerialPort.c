// SPDX-License-Identifier: GPL-2.0-or-later

// Debug kits have the chip, an LPC47M15x. Some adapters for the LPC port have a similar one, and Modxo works like one while the
// terminal is open on the PC. The names of its registers are from xemu (hw/xbox/lpc47m157.c)

#include "SerialPort.h"
#include "ioports.h"
#include <stdint.h>

#define LPC_INDEX_PORT 0x2E
#define LPC_DATA_PORT  0x2F

#define LPC_CONFIGURATION_START 0x55 // Written like the number of a register
#define LPC_CONFIGURATION_END   0xAA

// Registers of the chip. The first two are for all of it, the other ones are of the selected device.
#define LPC_DEVICE    0x07
#define LPC_OWN_PORT  0x26 // Lower half of LPC_INDEX_PORT
#define LPC_ENABLE    0x30
#define LPC_PORT_HIGH 0x60
#define LPC_PORT_LOW  0x61
#define LPC_INTERRUPT 0x70

#define LPC_DEVICE_SERIAL 0x04

// The port itself is a standard one, a 16550
#define SERIAL_PORT          0x3F8
#define SERIAL_DATA          (SERIAL_PORT + 0)
#define SERIAL_ENABLE_IRQS   (SERIAL_PORT + 1)
#define SERIAL_FIFO_CONTROL  (SERIAL_PORT + 2)
#define SERIAL_LINE_CONTROL  (SERIAL_PORT + 3)
#define SERIAL_MODEM_CONTROL (SERIAL_PORT + 4)
#define SERIAL_LINE_STATUS   (SERIAL_PORT + 5)
// Instead of the first two, while LINE_CONTROL_DIVISOR is set. 1 is 115200 baud.
#define SERIAL_DIVISOR_LOW  (SERIAL_PORT + 0)
#define SERIAL_DIVISOR_HIGH (SERIAL_PORT + 1)

#define FIFO_ENABLE_AND_CLEAR 0x07
#define LINE_CONTROL_8N1      0x03
#define LINE_CONTROL_DIVISOR  0x80
#define MODEM_CONTROL_DTR_RTS 0x03 // Tells the other end that we are ready
#define LINE_STATUS_CAN_SEND  0x20

#define NOTHING_THERE 0xFF // What a port without a device returns

#define SEND_TRIES 100000 // Each one takes about 1 us, and a byte 87 us

static bool isSerialPortFound;
static bool isSerialPortReady; // Not anymore after it stopped responding

static void lpcSelect(uint8_t reg) {
    IoOutputByte(LPC_INDEX_PORT, reg);
}

static uint8_t lpcRead(uint8_t reg) {
    lpcSelect(reg);
    return IoInputByte(LPC_DATA_PORT);
}

static void lpcWrite(uint8_t reg, uint8_t value) {
    lpcSelect(reg);
    IoOutputByte(LPC_DATA_PORT, value);
}

// Returns false if there is no chip
static bool enableSerialDevice(void) {
    bool isThere;

    lpcSelect(LPC_CONFIGURATION_START);
    isThere = lpcRead(LPC_OWN_PORT) == LPC_INDEX_PORT;
    if (isThere) {
        lpcWrite(LPC_DEVICE, LPC_DEVICE_SERIAL);
        lpcWrite(LPC_PORT_HIGH, SERIAL_PORT >> 8);
        lpcWrite(LPC_PORT_LOW, SERIAL_PORT & 0xFF);
        lpcWrite(LPC_INTERRUPT, 0); // None. The usual one is 4, that's the network card here.
        lpcWrite(LPC_ENABLE, 1);
    }
    lpcSelect(LPC_CONFIGURATION_END);
    return isThere;
}

void initSerialPort(void) {
    isSerialPortFound = false;
    isSerialPortReady = false;
    if (enableSerialDevice() == false) {
        return;
    }
    IoOutputByte(SERIAL_LINE_CONTROL, LINE_CONTROL_DIVISOR);
    IoOutputByte(SERIAL_DIVISOR_LOW, 1);
    IoOutputByte(SERIAL_DIVISOR_HIGH, 0);
    IoOutputByte(SERIAL_LINE_CONTROL, LINE_CONTROL_8N1);
    IoOutputByte(SERIAL_FIFO_CONTROL, FIFO_ENABLE_AND_CLEAR);
    IoOutputByte(SERIAL_MODEM_CONTROL, MODEM_CONTROL_DTR_RTS);
    IoOutputByte(SERIAL_ENABLE_IRQS, 0);
    isSerialPortFound = IoInputByte(SERIAL_LINE_STATUS) != NOTHING_THERE;
    isSerialPortReady = isSerialPortFound;
}

bool hasSerialPort(void) {
    return isSerialPortFound;
}

// If it's stuck or was unplugged, nothing more is sent. Waiting for every byte would make everything slow.
static void sendByte(uint8_t value) {
    for (int i = 0; i < SEND_TRIES; i++) {
        const uint8_t status = IoInputByte(SERIAL_LINE_STATUS);

        if (status == NOTHING_THERE) {
            break;
        }
        if (status & LINE_STATUS_CAN_SEND) {
            IoOutputByte(SERIAL_DATA, value);
            return;
        }
    }
    isSerialPortReady = false;
}

void sendTextSerial(const char* text) {
    for (; *text != '\0' && isSerialPortReady; text++) {
        if (*text == '\n') {
            sendByte('\r'); // Terminals need both
        }
        if (isSerialPortReady) {
            sendByte(*text);
        }
    }
}
