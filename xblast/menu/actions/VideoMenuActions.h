// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef _VIDEOMENUACTIONS_H_
#define _VIDEOMENUACTIONS_H_

#include "xblast/settings/xblastSettingsDefs.h"

void incrementVideoStandard(void* itemStr);
void decrementVideoStandard(void* itemStr);

void incrementVideoformat(void* itemStr);
void decrementVideoformat(void* itemStr);

void toggle480p(void* itemStr);
void toggle720p(void* itemStr);
void toggle1080i(void* itemStr);

void toggleVGA(void* itemStr);

#endif
