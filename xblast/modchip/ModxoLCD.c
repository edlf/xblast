// SPDX-License-Identifier: GPL-2.0-or-later

#include "ModxoLCD.h"
#include "BootLCD.h"
#include "LCDRingBuffer.h"
#include "ModchipControl.h"
#include "ModchipRegisters.h"
#include "xblast/settings/xblastSettingsDefs.h"

// Commands of the modchip
#define SELECT_I2C    1 // Then the address of the display
#define REMOVE_PREFIX 2
#define SET_PREFIX    3 // Then the byte to send before each one

// Pins of the I2C adapter. The other 4 are the data.
#define ADAPTER_RS        0x01 // Text, instead of a command
#define ADAPTER_E         0x04 // The display reads the data when it goes back to 0
#define ADAPTER_BACKLIGHT 0x08

#define WRITES_PER_NIBBLE 3

// The first byte that an US2066 gets
#define US2066_COMMAND 0x80
#define US2066_TEXT    0x40

// Commands of the US2066. It has 3 sets of them.
#define US2066_BASIC_SET    0x28
#define US2066_EXTENDED_SET 0x2A
#define US2066_OLED_SET     0x79 // From the extended set
#define US2066_END_OLED_SET 0x78
#define US2066_CONTRAST     0x81 // OLED set. Then the value.

static bool isBacklightOn;

static bool isUS2066(void) {
    return xblastSettings.LCDsettings.lcdType == LCDTYPE_US2066;
}

void ModxoLCD_init(void) {
    WriteToIO(MODXO_LCD_COMMAND, SELECT_I2C);
    WriteToIO(MODXO_LCD_COMMAND, xblastSettings.LCDsettings.i2cAddress);
    if (isUS2066() == false) {
        WriteToIO(MODXO_LCD_COMMAND, REMOVE_PREFIX);
    }
}

void ModxoLCD_startUS2066(void) {
    static const struct {
        bool    isData; // For the command before it
        uint8_t value;
    } bytes[] = {
        {false,             US2066_EXTENDED_SET},
        {false,                            0x71}, // Power supply
        { true,                            0x00}, // 3.3V
        {false,                US2066_BASIC_SET},
        {false,                    DISP_CONTROL}, // Display off
        {false,             US2066_EXTENDED_SET},
        {false,                 US2066_OLED_SET},
        {false,                            0xD5}, // Clock
        {false,                            0x70},
        {false,             US2066_END_OLED_SET},
        {false, DISP_EXT_CONTROL | DISP_NW_FLAG}, // 4 lines
        {false,                            0x06}, // Direction of the lines and columns
        {false,                            0x72}, // Characters
        { true,                            0x00},
        {false,                 US2066_OLED_SET},
        {false,                            0xDA}, // Order of the columns
        {false,                            0x10},
        {false,                            0xDC}, // Pins that aren't used
        {false,                            0x00},
        {false,                            0xD9}, // Charge time
        {false,                            0xF1},
        {false,                            0xDB}, // Voltage when a pixel is off
        {false,                            0x40},
        {false,             US2066_END_OLED_SET},
        {false,                US2066_BASIC_SET},
        {false,                      DISP_CLEAR},
        {false,      DISP_CONTROL | DISP_D_FLAG}, // Display on, no cursor
    };

    for (int i = 0; i < sizeof(bytes) / sizeof(bytes[0]); i++) {
        if (bytes[i].isData) {
            putInLCDRingBuffer(bytes[i].value, true, 0);
        } else {
            WriteLCDCommand(bytes[i].value);
        }
    }
}

int ModxoLCD_getWriteCount(void) {
    return isUS2066() ? 1 : 2 * WRITES_PER_NIBBLE;
}

bool ModxoLCD_write(uint8_t data, bool isText, int writeNumber) {
    uint8_t pins;

    if (isUS2066()) {
        WriteToIO(MODXO_LCD_COMMAND, SET_PREFIX);
        WriteToIO(MODXO_LCD_COMMAND, isText ? US2066_TEXT : US2066_COMMAND);
        WriteToIO(MODXO_LCD_DATA, data);
        return true;
    }

    // The first 4 bits, then the others. For each half, E goes from 0 to 1 and back.
    pins = writeNumber < WRITES_PER_NIBBLE ? data & 0xF0 : data << 4;
    if (isText) {
        pins |= ADAPTER_RS;
    }
    if (isBacklightOn) {
        pins |= ADAPTER_BACKLIGHT;
    }
    if (writeNumber % WRITES_PER_NIBBLE == 1) {
        pins |= ADAPTER_E;
    }
    WriteToIO(MODXO_LCD_DATA, pins);
    return writeNumber % WRITES_PER_NIBBLE == 2;
}

void ModxoLCD_setBacklight(uint8_t value) {
    const bool wasOn = isBacklightOn;

    isBacklightOn    = value > 0;
    if (isBacklightOn != wasOn) {
        WriteLCDCommand(DISP_CONTROL | DISP_D_FLAG); // It's sent with anything, and the display is already on
    }
}

void ModxoLCD_setContrast(uint8_t value) {
    if (isUS2066()) {
        WriteLCDCommand(US2066_EXTENDED_SET);
        WriteLCDCommand(US2066_OLED_SET);
        WriteLCDCommand(US2066_CONTRAST);
        WriteLCDCommand(value * 255 / 100);
        WriteLCDCommand(US2066_END_OLED_SET);
        WriteLCDCommand(US2066_BASIC_SET);
    }
}
