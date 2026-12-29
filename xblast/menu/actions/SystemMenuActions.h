// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef _SYSTEMMENUACTIONS_H_
#define _SYSTEMMENUACTIONS_H_

void toggleBGColor(void* itemStr);
void bgColorString(char* stringOut);

void incrementFanSpeed(void* itemStr);
void decrementFanSpeed(void* itemStr);

void toggleUDMA(void* itemStr);

void incrementGameRegion(void* itemStr);
void decrementGameRegion(void* itemStr);

void incrementDVDRegion(void* itemStr);
void decrementDVDRegion(void* itemStr);


#endif
