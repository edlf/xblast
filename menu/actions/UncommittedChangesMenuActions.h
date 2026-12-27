/*
 * UncommittedChangesMenuActions.h
 *
 *  Created on: Jan 9, 2017
 *      Author: cromwelldev
 */

#ifndef UNCOMMITTEDCHANGESMENUACTIONS_H_
#define UNCOMMITTEDCHANGESMENUACTIONS_H_

#include "TextMenu.h"

extern bool changeReverted;

TEXTMENU   *generateMenuEntries(void);

void        revertOSChange(void *change);
void        revertBootScriptChange(void *ignored);
void        revertBackupEEPROMChange(void *ignored);
void        revertEEPROMChange(void *change);

#endif /* UNCOMMITTEDCHANGESMENUACTIONS_H_ */
