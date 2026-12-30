// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * functionsAccessor.h
 *
 *  Created on: May 6, 2017
 *      Author: bennyboy
 */

#ifndef FUNCTIONSACCESSOR_H_
#define FUNCTIONSACCESSOR_H_

#include "ModchipRegisters.h"
#include <stdbool.h>
#include <stdint.h>

bool    gpiFunction(uint8_t port);
bool    gpoFunction(uint8_t port, uint8_t value);
bool    waitFunction(int ms);
bool    bootFunction(FlashBank bank);
bool    fanFunction(uint8_t value);
bool    ledFunction(const char* value);
bool    lcdPrintFunction(uint8_t line, const char* text, uint8_t stringLength);
bool    lcdClearLineFunction(uint8_t line);
bool    lcdResetFunction(void);
bool    lcdBacklightFunction(uint8_t value);
bool    lcdPowerFunction(uint8_t value);
uint8_t SPIRead(void);
bool    SPIWrite(uint8_t data);
uint8_t XPADRead(int xpadVariable);

bool    emergencyEscape(void);

#endif /* XBLAST_SCRIPTENGINE_FUNCTIONSACCESSOR_H_ */
