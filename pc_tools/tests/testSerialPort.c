// SPDX-License-Identifier: GPL-2.0-or-later

#include "ioports.h"
#include "string.h"
#include "tests.h"

static uint8_t readPort(uint16_t port);
static void    writePort(uint16_t port, uint8_t value);

// The makefile hides everything defined here from the other tests
#define IoInputByte(port)         readPort(port)
#define IoOutputByte(port, value) writePort(port, value)
#include "drivers/pci/SerialPort.c"

// A Super I/O chip with a serial port. Everything returns 0xFF without it, like on a normal console.
static struct {
    bool     isThere;
    bool     isPortMissing; // Only the serial port
    bool     isStuck;       // Never ready to send
    int      sendsLeft;     // Then it's unplugged
    int      busyReads;     // That many before each byte is sent
    int      busyLeft;
    bool     isConfiguring;
    uint8_t  selected;
    uint8_t  device;
    uint8_t  registers[256]; // Of the serial port
    uint8_t  lineControl, fifoControl, modemControl, enabledIRQs;
    uint8_t  divisor[2];
    char     received[200];
    uint32_t receivedCount;
    uint32_t statusReads;
    uint32_t chipWrites;
} chip;

static bool isPortOn(void) {
    return chip.isThere && chip.isPortMissing == false && chip.registers[0x30] == 1 && chip.registers[0x60] == 0x03 && chip.registers[0x61] == 0xF8;
}

static uint8_t readPort(uint16_t port) {
    if (port == 0x2F) {
        if (chip.isThere == false || chip.isConfiguring == false) {
            return 0xFF;
        }
        return chip.selected == 0x26 ? 0x2E : chip.registers[chip.selected];
    }

    CHECK(port == 0x3FD);
    chip.statusReads++;
    if (isPortOn() == false) {
        return 0xFF;
    }
    if (chip.isStuck || chip.busyLeft > 0) {
        chip.busyLeft--;
        return 0x00;
    }
    return 0x60;
}

static void writeChip(uint16_t port, uint8_t value) {
    if (port == 0x2E) {
        if (value == 0x55 || value == 0xAA) {
            chip.isConfiguring = value == 0x55;
        }
        chip.selected = value;
        return;
    }
    CHECK(chip.isConfiguring && chip.isThere); // Nothing is written if the chip isn't there
    chip.chipWrites++;
    if (chip.selected == 0x07) {
        chip.device = value;
    } else {
        CHECK(chip.device == 4);
        chip.registers[chip.selected] = value;
    }
}

static void writePort(uint16_t port, uint8_t value) {
    if (port == 0x2E || port == 0x2F) {
        writeChip(port, value);
        return;
    }

    CHECK(chip.isThere && chip.isConfiguring == false);
    switch (port) {
    case 0x3F8:
    case 0x3F9:
        if (chip.lineControl & 0x80) {
            chip.divisor[port - 0x3F8] = value;
        } else if (port == 0x3F9) {
            chip.enabledIRQs = value;
        } else {
            CHECK(chip.busyLeft <= 0 && chip.isStuck == false);
            chip.received[chip.receivedCount++] = value;
            chip.busyLeft                       = chip.busyReads;
            if (--chip.sendsLeft == 0) {
                chip.isThere = false;
            }
        }
        break;
    case 0x3FA:
        chip.fifoControl = value;
        break;
    case 0x3FB:
        chip.lineControl = value;
        break;
    case 0x3FC:
        chip.modemControl = value;
        break;
    default:
        CHECK(false);
    }
}

static void start(bool isThere) {
    memset(&chip, 0, sizeof(chip));
    chip.isThere         = isThere;
    chip.registers[0x70] = 4; // Must be changed
    chip.enabledIRQs     = 0x0F;
}

static bool hasReceived(const char* text) {
    return chip.receivedCount == strlen(text) && memcmp(chip.received, text, chip.receivedCount) == 0;
}

static void testMissing(void) {
    startTest("Serial port: console without one");
    start(false);
    initSerialPort();
    CHECK(hasSerialPort() == false);
    CHECK(chip.isConfiguring == false && chip.chipWrites == 0 && chip.statusReads == 0);
    sendTextSerial("Text\n");
    CHECK(chip.receivedCount == 0 && chip.statusReads == 0);

    start(true); // The chip answers, but the port doesn't
    chip.isPortMissing = true;
    initSerialPort();
    CHECK(hasSerialPort() == false);
    sendTextSerial("Text\n");
    CHECK(chip.receivedCount == 0 && chip.statusReads == 1);
}

static void testSending(void) {
    startTest("Serial port: setup and messages");
    start(true);
    initSerialPort();
    CHECK(chip.isConfiguring == false && isPortOn() && hasSerialPort());
    CHECK(chip.registers[0x70] == 0 && chip.enabledIRQs == 0); // Interrupt 4 is the one of the network card
    CHECK(chip.divisor[0] == 1 && chip.divisor[1] == 0 && chip.lineControl == 0x03);
    CHECK(chip.fifoControl == 0x07 && chip.modemControl == 0x03);

    sendTextSerial("");
    CHECK(hasReceived(""));
    chip.busyReads = 90;
    sendTextSerial("One\nTwo");
    sendTextSerial("\n");
    CHECK(hasReceived("One\r\nTwo\r\n"));
}

static void testFailures(void) {
    startTest("Serial port: stuck or unplugged");
    start(true);
    initSerialPort();
    chip.isStuck = true;
    sendTextSerial("Text\n");
    CHECK(chip.statusReads <= SEND_TRIES + 1); // Only waits once
    CHECK(hasSerialPort());                    // The messages don't go to the Arduino instead
    chip.isStuck     = false;
    chip.statusReads = 0;
    sendTextSerial("Text\n");
    CHECK(chip.receivedCount == 0 && chip.statusReads == 0);

    initSerialPort(); // Restarting XBlast OS tries again
    sendTextSerial("A");
    CHECK(hasReceived("A"));

    chip.sendsLeft   = 2;
    chip.statusReads = 0;
    sendTextSerial("BCDE\n");
    CHECK(hasReceived("ABC") && chip.statusReads == 3); // No waiting for the rest
}

void testSerialPort(void) {
    testMissing();
    testSending();
    testFailures();
}
