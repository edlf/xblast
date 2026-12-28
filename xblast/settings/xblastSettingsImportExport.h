/*
 * xblastSettingsImportExport.h
 *
 *  Created on: Aug 11, 2016
 *      Author: cromwelldev
 */

#ifndef XBLASTSETTINGSIMPORTEXPORT_H_
#define XBLASTSETTINGSIMPORTEXPORT_H_

#include "xblastSettingsDefs.h"

// The file is C:\XBlast\xblast.cfg. These return 0 if it worked, 2 if the partition can't be opened, 3 if there's no file, 4 if it
// can't be read, or 5 if it can't be written.
int  LPCMod_ReadCFGFromHDD(_LPCmodSettings* newSettings); // The current ones, with what's in the file
int  LPCMod_SaveCFGToHDD(void);

// Makes the pointers go to these settings, in the order of xblastcfgstrings
void setCFGFileTransferPtr(_LPCmodSettings* tempLPCmodSettings, _settingsPtrStruct* settingsStruct);

void importNewSettingsFromCFGLoad(_LPCmodSettings* newSettings);

#endif /* XBLASTSETTINGSIMPORTEXPORT_H_ */
