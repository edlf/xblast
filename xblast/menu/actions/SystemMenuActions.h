// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef _SYSTEMMENUACTIONS_H_
#define _SYSTEMMENUACTIONS_H_

void nextTheme(void* itemStr);
void previousTheme(void* itemStr);

void incrementFanSpeed(void* itemStr);
void decrementFanSpeed(void* itemStr);

// Also says if it isn't used yet, or can't be
void getModchipChoiceText(char* text);
void nextModchip(void* itemStr);
void previousModchip(void* itemStr);

void toggleUDMA(void* itemStr);
void toggleScreenSaver(void* itemStr);

void incrementGameRegion(void* itemStr);
void decrementGameRegion(void* itemStr);

void incrementDVDRegion(void* itemStr);
void decrementDVDRegion(void* itemStr);


#endif
