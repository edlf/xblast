// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * MenuInits.h
 *
 *  Created on: Sep 14, 2016
 *      Author: bennyboy
 */

#ifndef MENU_MENUINITS_H_
#define MENU_MENUINITS_H_

#include "MenuActions.h"

void      IconMenuInit(void);
// Frees the icons and all the menus below
void      IconMenuFree(void);

// Generated only once. Static entries.
TEXTMENU* BankSelectMenuInit(void);
TEXTMENU* DeveloperMenuInit(void);
TEXTMENU* DiagnosticsMenuInit(void);
TEXTMENU* DrivesMenuInit(void);
TEXTMENU* eepromEditMenuDynamic(void);
TEXTMENU* LCDMenuInit(void);
TEXTMENU* LEDMenuInit(void);
TEXTMENU* NetworkMenuInit(void);
TEXTMENU* ResetMenuInit(void);
TEXTMENU* TextMenuInit(void);
TEXTMENU* VideoMenuInit(void);

// If there's anything to show in BootSettingsMenuDynamic
bool      hasBootSettings(void);

// Generated on the fly. Must free any alloc on exit.
void      BootSettingsMenuDynamic(void* unused);
void      TSOPMenuDynamic(void* unused);
void      BIOSNamesMenuDynamic(void* unused);
void      SystemMenuDynamic(void* unused);
void      EepromMenuDynamic(void* unused);
void      UncommittedChangesMenuDynamic(void* unused);
void      XBlastScriptMenuDynamic(void* unused);
void      TSOPBankSelectMenuDynamic(void* bank);
void      BankSelectDynamic(void* bank);
void      LargeHDDMenuDynamic(void* drive);

#endif /* MENU_MENUINITS_H_ */
