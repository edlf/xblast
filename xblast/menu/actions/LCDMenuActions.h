// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef _LCDMENUACTIONS_H_
#define _LCDMENUACTIONS_H_

void LCDToggleEN5V(void* itemStr);
void LCDChangeLCDType(void* itemStr);
void LCDDecreaseAddress(void* itemStr);
void LCDIncreaseAddress(void* itemStr);
void LCDIncrementBacklight(void* itemStr);
void LCDDecrementBacklight(void* itemStr);
void LCDIncrementContrast(void* itemStr);
void LCDDecrementContrast(void* itemStr);
void LCDToggleDisplayBootMsg(void* itemStr);
void LCDToggledisplayBIOSNameBoot(void* itemStr);
void LCDToggledisplayCustomTextBoot(void* itemStr);
void editCustomString(void* lineNumber);

void LCDDecreaseNbLines(void* itemStr);
void LCDIncreaseNbLines(void* itemStr);
void LCDDecreaseLineLength(void* itemStr);
void LCDIncreaseLineLength(void* itemStr);

#endif
