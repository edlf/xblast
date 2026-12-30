// SPDX-License-Identifier: GPL-2.0-or-later

#include "fakeLcd.h"
#include "lpcmod_v1.h"
#include "string.h"
#include "tests.h"
#include "xblast/HardwareIdentifier.h"

FakeLcd  fakeLcd;
uint32_t fakeLcdTime;

void     resetFakeLcd(void) {
    memset(&fakeLcd, 0, sizeof(fakeLcd));
}

static void runCommand(uint8_t command) {
    fakeLcd.readyTime = fakeLcdTime + (command <= 0x03 ? 1520 : 37);
    if (command & 0x80) {
        fakeLcd.address = command & 0x7F;
    } else if ((command & 0xE0) == 0x20) {
        fakeLcd.isExtended = command & 0x04;
        if (command & 0x10) {
            fakeLcd.readyTime = fakeLcdTime + 100;
        }
    } else if (command == 0x01 && fakeLcd.isExtended == false) {
        memset(fakeLcd.memory, ' ', sizeof(fakeLcd.memory));
        fakeLcd.address = 0;
    }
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
            fakeLcd.memory[fakeLcd.address] = value;
            fakeLcd.address                 = (fakeLcd.address + 1) % 128;
            fakeLcd.readyTime               = fakeLcdTime + 37;
        } else {
            runCommand(value);
        }
    }
}

// The display reads its pins when E (0x04) goes back to 0
void fakeLcdWrite(uint16_t port, uint8_t value) {
    if (port == LCD_DATA && isXecuter3() == false) {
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
