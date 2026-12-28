// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef _MODCHIPMENUACTIONS_H_
#define _MODCHIPMENUACTIONS_H_

#include "MenuInits.h"

#define BIOSNAMEMAXLENGTH 20

void decrementActiveBank(void* itemStr);
void incrementActiveBank(void* itemStr);

void decrementAltBank(void* itemStr);
void incrementAltBank(void* itemStr);

void decrementbootTimeout(void* itemStr);
void incrementbootTimeout(void* itemStr);

void toggleQuickboot(void* itemStr);

void resetSettings(void* ignored);

void editBIOSName(void* bankID);

void toggleTSOPcontrol(void* itemStr);
void toggleTSOPhide(void* itemStr);

#endif
