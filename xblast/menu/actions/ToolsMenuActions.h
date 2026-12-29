// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef _TOOLSMENUACTIONS_H_
#define _TOOLSMENUACTIONS_H_

#include "BootEEPROM.h"
#include "TextMenu.h"
#include <stdbool.h>

void saveEEPromToFlash(void* ignored);
void restoreEEPromFromFlash(void* ignored);
#ifdef DEV_FEATURES
void eraseEEPromFromFlash(void* ignored);
#endif
void dumpEEPROM(void* ignored);
void warningDisplayEepromEditMenu(void* ignored);
void wipeEEPromUserSettings(void* ignored);

// void TSOPRecoveryReboot(void *ignored);

#ifdef DEV_FEATURES
void saveXBlastcfg(void* ignored);
#endif
void                 loadXBlastcfg(void* ignored);

const char*          getForcedBankText(void);
void                 prevA19controlModBootValue(void* itemPtr);
void                 nextA19controlModBootValue(void* itemPtr);

void                 replaceEEPROMContentFromBuffer(EEPROMDATA* eepromPtr);

extern bool          systemSettingsReplaced;

extern TEXTMENUITEM* saveEEPROMPtr;
extern TEXTMENUITEM* restoreEEPROMPtr;
extern TEXTMENUITEM* editEEPROMPtr;

#ifdef DEV_FEATURES
extern TEXTMENUITEM* eraseEEPROMPtr;
#endif

#endif
