// SPDX-License-Identifier: GPL-2.0-or-later

#include "fakeLcd.h"
#include "ModchipRegisters.h"
#include "string.h"
#include "tests.h"
#include "xblast/HardwareIdentifier.h"

FakeLcd  fakeLcd;
uint32_t fakeLcdTime;

// What the firmware of the Modxo remembers
static struct {
    uint8_t  command; // Waits for its value, 0 if there is none
    uint8_t  address;
    bool     hasPrefix;
    uint8_t  prefix;
    uint32_t sentTime; // When the last byte is on its way
} modxo;

// The US2066
static struct {
    bool    isOledSet;
    uint8_t command; // Waits for its value, 0 if there is none
} oled;

void resetFakeLcd(void) {
    memset(&fakeLcd, 0, sizeof(fakeLcd));
    memset(&modxo, 0, sizeof(modxo));
    memset(&oled, 0, sizeof(oled));
    modxo.sentTime = fakeLcdTime;
}

static void runCommand(uint8_t command) {
    fakeLcd.readyTime = fakeLcdTime + (command <= 0x03 ? 1520 : 37);
    if (command & 0x80) {
        fakeLcd.address = command & 0x7F;
    } else if ((command & 0xE0) == 0x20) {
        fakeLcd.isExtended = command & 0x04;
        if (command & 0x10) {
            fakeLcd.is4Bit    = false;
            fakeLcd.readyTime = fakeLcdTime + 100;
        }
    } else if (command == 0x01 && fakeLcd.isExtended == false) {
        memset(fakeLcd.memory, ' ', sizeof(fakeLcd.memory));
        fakeLcd.address = 0;
    } else if ((command & 0xF8) == 0x08 && fakeLcd.isExtended == false) {
        fakeLcd.isOff = (command & 0x04) == 0;
    }
}

static void addCharacter(char c) {
    fakeLcd.memory[fakeLcd.address] = c;
    fakeLcd.address                 = (fakeLcd.address + 1) % 128;
    fakeLcd.readyTime               = fakeLcdTime + 37;
}

static void readPins(uint8_t nibble, bool isText) {
    if (fakeLcdTime < fakeLcd.readyTime) {
        fakeLcd.earlyCount++;
    }
    if (fakeLcd.is4Bit == false) {
        CHECK(isText == false && (nibble == 3 || nibble == 2));
        fakeLcd.is4Bit = nibble == 2;
        runCommand(nibble << 4);
    } else if (fakeLcd.hasHighNibble == false) {
        fakeLcd.highNibble    = nibble;
        fakeLcd.hasHighNibble = true;
    } else {
        const uint8_t value   = fakeLcd.highNibble << 4 | nibble;

        fakeLcd.hasHighNibble = false;
        if (isText) {
            addCharacter(value);
        } else {
            runCommand(value);
        }
    }
}

static void readOledCommand(uint8_t value) {
    if (oled.command != 0) {
        CHECK(oled.isOledSet); // The other ones get theirs as text
        if (oled.command == 0x81) {
            fakeLcd.contrast = value;
        }
        oled.command = 0;
    } else if (oled.isOledSet) {
        CHECK(value == 0x78 || value == 0x81 || value == 0xD5 || value == 0xD9 || value == 0xDA || value == 0xDB || value == 0xDC);
        oled.isOledSet = value != 0x78;
        oled.command   = oled.isOledSet ? value : 0;
    } else if ((value & 0xFC) == 0x28) {
        fakeLcd.isExtended = value & 0x02;
    } else if (fakeLcd.isExtended) {
        CHECK(value == 0x71 || value == 0x72 || value == 0x79 || value == 0x09 || value == 0x06);
        oled.isOledSet = value == 0x79;
        oled.command   = value == 0x71 || value == 0x72 ? value : 0;
    } else {
        runCommand(value);
    }
}

static void readOledByte(uint8_t prefix, uint8_t value) {
    if (fakeLcdTime < fakeLcd.readyTime) {
        fakeLcd.earlyCount++;
    }
    CHECK(prefix == 0x80 || prefix == 0x40);
    if (prefix == 0x80) {
        readOledCommand(value);
    } else if (oled.command != 0) {
        CHECK(oled.isOledSet == false);
        oled.command = 0;
    } else {
        addCharacter(value);
    }
}

// The HD44780 reads its pins when E (0x04) goes back to 0
static void setAdapterPins(uint8_t value) {
    fakeLcd.isBacklightOn = value & 0x08;
    if ((fakeLcd.pins & 0x04) && (value & 0x04) == 0) {
        readPins(value >> 4, value & 0x01);
    }
    fakeLcd.pins = value;
}

static void writeModxoCommand(uint8_t value) {
    if (modxo.command == 0) {
        CHECK(value >= 1 && value <= 3);
        if (value == 2) {
            modxo.hasPrefix = false;
        } else {
            modxo.command = value;
        }
        return;
    }
    if (modxo.command == 1) {
        modxo.address = value;
    } else {
        modxo.hasPrefix = true;
        modxo.prefix    = value;
    }
    modxo.command = 0;
}

// Nobody answers at the other addresses, and the console isn't told
static void writeModxoData(uint8_t value) {
    if (fakeLcdTime - modxo.sentTime < 280) { // The last byte could be lost
        fakeLcd.earlyCount++;
    }
    modxo.sentTime = fakeLcdTime;
    CHECK(modxo.command == 0);
    if (modxo.address == FAKE_US2066_ADDRESS && modxo.hasPrefix) {
        readOledByte(modxo.prefix, value);
    } else if (modxo.address == FAKE_ADAPTER_ADDRESS) {
        if (modxo.hasPrefix) {
            setAdapterPins(modxo.prefix);
        }
        setAdapterPins(value);
    }
}

// The display reads its pins when E (0x04) goes back to 0
void fakeLcdWrite(uint16_t port, uint8_t value) {
    if (isModxo()) {
        CHECK(port == MODXO_LCD_COMMAND || port == MODXO_LCD_DATA);
        if (port == MODXO_LCD_COMMAND) {
            writeModxoCommand(value);
        } else {
            writeModxoData(value);
        }
    } else if (port == LCD_DATA && isXecuter3() == false) {
        if ((fakeLcd.pins & 0x04) && (value & 0x04) == 0) {
            readPins((value & 0x20) >> 2 | (value & 0x40) >> 4 | (value & 0x08) >> 2 | (value & 0x10) >> 4, value & 0x02);
        }
        fakeLcd.pins = value;
    } else if (port == X3_DISP_O_DAT && isXecuter3()) {
        fakeLcd.pins = value;
    } else if (port == X3_DISP_O_CMD && isXecuter3()) {
        if ((fakeLcd.command & 0x04) && (value & 0x04) == 0) {
            readPins(fakeLcd.pins >> 4, value & 0x01);
        }
        fakeLcd.command = value;
    }
}
