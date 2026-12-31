// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * PowerManagement.h
 *
 *  Created on: Dec 11, 2016
 *      Author: cromwelldev
 */

#ifndef POWERMANAGEMENT_H_
#define POWERMANAGEMENT_H_

#include "FlashDriver.h"

void assertBankScriptExecBankBoot(void* data);
void assertBankScriptExecTSOPBoot(void* data);
void BootOriginalBios(FlashBank bank);
void BootModBios(FlashBank bank);

bool canPowerDown(void);

// Before a reboot, or before something else uses the RAM. Nothing writes to it behind our back after this.
void stopDevices(void);

// For right before a function that stops the hard drive, that can take several seconds
void showStoppingDrive(const char* title);

#endif /* POWERMANAGEMENT_H_ */
