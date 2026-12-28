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
TEXTMENU *BankSelectMenuInit(void);
TEXTMENU *CDMenuInit(void);
TEXTMENU *DeveloperMenuInit(void);
TEXTMENU *eepromEditMenuDynamic(void);
TEXTMENU *HDDMenuInit(void);
TEXTMENU *LCDMenuInit(void);
TEXTMENU *LEDMenuInit(void);
TEXTMENU *ModchipMenuInit(void);
TEXTMENU *NetworkMenuInit(void);
TEXTMENU *ResetMenuInit(void);
TEXTMENU *SystemMenuInit(void);
void      openSystemMenu(void *menu);
TEXTMENU *TextMenuInit(void);
TEXTMENU *ToolsMenuInit(void);
TEXTMENU *VideoMenuInit(void);

// Generated on the fly. Must free any alloc on exit.
void      UncommittedChangesMenuDynamic(void *unused);
void      XBlastScriptMenuDynamic(void *unused);
void      TSOPBankSelectMenuDynamic(void *bank);
void      BankSelectDynamic(void *bank);
void      LargeHDDMenuDynamic(void *drive);

#endif /* MENU_MENUINITS_H_ */
