#ifndef _RUNSCRIPTMENUACTIONS_H_
#define _RUNSCRIPTMENUACTIONS_H_
/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#include "BootFATX.h"
#include <stdbool.h>

bool loadScriptFromHDD(char *filename, FATXFILEINFO *fileinfo);
bool hasBankScript(void);
void runScriptFromHDD(void *ignored);

void saveScriptToFlash(void *ignored);
void loadScriptFromFlash(void *ignored);
void toggleRunBootScript(void *itemStr);
void toggleRunBankScript(void *itemStr);
void deleteFlashScriptFromFlash(void *ignored);

#endif
