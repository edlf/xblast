// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef _ModxoLCD_H_
#define _ModxoLCD_H_

#include <stdbool.h>
#include <stdint.h>

// The LCD of a Modxo is connected with I2C. The modchip only passes on what it gets: there is no way to know if the display
// has received it, or if there is one. There are two kinds:
// - HD44780 and KS0073 with an I2C adapter (PCF8574) on their pins. PrometheOS calls it LCDXXXX.
// - US2066, an OLED display that has I2C itself. PrometheOS calls it HD44780.

// How long the modchip needs for each I2C write, in us. It takes up to 0.3ms. The next one could be lost before that,
// because the modchip only waits 0.1ms for the end of the short ones.
#define MODXO_LCD_WRITE_TIME 300

// To call before anything else, and when the settings have changed
void ModxoLCD_init(void);

// What an US2066 needs after ModxoLCD_init(). The others start as on any modchip.
void ModxoLCD_startUS2066(void);

// How many I2C writes a byte needs, and one of them. Returns true if the display has something to do after this one.
int  ModxoLCD_getWriteCount(void);
bool ModxoLCD_write(uint8_t data, bool isText, int writeNumber);

// In percent. The backlight of an I2C adapter is only on or off, and its contrast is changed with a screwdriver.
// An US2066 has no backlight.
void ModxoLCD_setBacklight(uint8_t value);
void ModxoLCD_setContrast(uint8_t value);

#endif // _ModxoLCD_H_
