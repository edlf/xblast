// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * xblastSettingsImportExport.h
 *
 *  Created on: Aug 11, 2016
 *      Author: cromwelldev
 */

#ifndef XBLASTSETTINGSIMPORTEXPORT_H_
#define XBLASTSETTINGSIMPORTEXPORT_H_

#include "xblastSettingsDefs.h"

typedef enum {
    CFGResult_OK,
    CFGResult_NoPartition, // It can't be opened
    CFGResult_NoFile,
    CFGResult_ReadError,
    CFGResult_WriteError
} CFGResult;

// The file is C:\XBlast\xblast.cfg
CFGResult readSettingsFile(XBlastSettings* newSettings); // The current ones, with what's in the file
CFGResult saveSettingsFile(void);

#define CFG_LINE_SIZE 48 // The longest one is 36 characters

// Makes the line of a setting in the file, setting is its index in settingInfos. Without the end of the line. Returns false if the value isn't a valid one.
bool getCFGLine(XBlastSettings* settings, int setting, char line[CFG_LINE_SIZE]);

void importNewSettingsFromCFGLoad(const XBlastSettings* newSettings);

#endif /* XBLASTSETTINGSIMPORTEXPORT_H_ */
