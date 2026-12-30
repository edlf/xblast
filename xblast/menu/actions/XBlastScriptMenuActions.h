// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef _XBLASTSCRIPTMENUACTIONS_H_
#define _XBLASTSCRIPTMENUACTIONS_H_

#include "BootFATX.h"
#include <stdbool.h>

bool loadScriptFromHDD(const char* path, FATXFILEINFO* fileinfo);
bool hasBankScript(void);
void runScriptFromHDD(void* ignored);

void saveScriptToFlash(void* ignored);
void loadScriptFromFlash(void* ignored);
void toggleRunBootScript(void* itemStr);
void toggleRunBankScript(void* itemStr);
void deleteFlashScriptFromFlash(void* ignored);

#endif
