// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef _RESETMENUACTIONS_H_
#define _RESETMENUACTIONS_H_

void QuickReboot(void* ignored);
void SlowReboot(void* ignored);
void PowerOff(void* ignored);

void SlowRebootNoSave(void* ignored);
void QuickRebootNoSave(void* ignored);
void PowerOffNoSave(void* ignored);
void ReturnToDashboard(void* ignored);
void Restart_Xblast(void* ignored);

#endif
