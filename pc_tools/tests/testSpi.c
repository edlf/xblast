// SPDX-License-Identifier: GPL-2.0-or-later

#include "fakes.h"
#include "ioports.h"
#include "tests.h"

static uint8_t readPort(uint16_t port);
static void    writePort(uint16_t port, uint8_t value);

// The makefile hides everything defined here from the other tests
#define IoInputByte(port)         readPort(port)
#define IoOutputByte(port, value) writePort(port, value)

#ifdef SPITRACE
// Where the debug messages go
#include "SerialPort.h"
#include "lib/time/timeManagement.h"
#include "string.h"
#include "xblast/modchip/xblastDebug.h"
static bool isSerialThere, isArduinoForced;
static char serialText[100];

static void addSerialText(const char* text) {
    strcpy(&serialText[strlen(serialText)], text);
}

#undef DEBUG_FORCE_ARDUINO
#define DEBUG_FORCE_ARDUINO isArduinoForced
#define hasSerialPort()     isSerialThere
#define sendTextSerial      addSerialText
#define wait_us_blocking(us)
#endif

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
    char     text[100];                // One character each time it's selected
    uint32_t textLength;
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
        if ((changed & CHIP_SELECT) && device.receivedCount == 8 && device.textLength < sizeof(device.text) - 1) {
            device.text[device.textLength++] = device.received;
        }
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

#ifdef SPITRACE
static void checkMessage(const char* serial, const char* arduino) {
    memset(device.text, 0, sizeof(device.text));
    device.textLength = 0;
    serialText[0]     = '\0';
    printTextSPI("name", "Number %d\n", 12);
    printTextSPI("name", NULL);
    CHECK(strcmp(serialText, serial) == 0);
    CHECK(strcmp(device.text, arduino) == 0);
}

static void testMessages(void) {
    static const char text[] = "[name] Number 12\n[name]\n";

    startTest("Debug messages: serial port or Arduino");
    resetXbox(MODCHIP_ID_V1, false);
    gpoFunction(0xF, 4); // Not selected

    checkMessage("", text); // No Super I/O chip
    isSerialThere = true;
    checkMessage(text, "");
    isArduinoForced = true;
    checkMessage("", text);
    isSerialThere = false;
    checkMessage("", text);
    isArduinoForced = false;
}
#endif

void testSpi(void) {
#ifdef SPITRACE
    testMessages();
#endif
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
