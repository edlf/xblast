// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef _HDDINFOMENUACTIONS_H_
#define _HDDINFOMENUACTIONS_H_

#include <stdint.h>

const char* getDriveName(uint8_t driveId);                       // Master or Slave
void        showDriveHeader(const char* title, uint8_t driveId); // UiHeader() with the name of the drive

void        DisplayHDDInfo(void* drive);
void        DisplayPartitionInfo(void* drive);

#endif
