// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef _HDDFORMATMENUACTIONS_H_
#define _HDDFORMATMENUACTIONS_H_

#include <stdbool.h>

extern bool partitionsReplaced; // The partition table has other partitions now, so the menu has to be opened again

bool        isFormatting(void); // One of these, the power has to stay on

void        FormatCacheDrives(void* drive);
void        FormatDriveC(void* drive);
void        FormatDriveE(void* drive);

// These make new F: and G: partitions
void        FormatOnlyF(void* drive);
void        FormatEqualFAndG(void* drive);
void        Format120GBFAndG(void* drive); // All of F: is below 137GB, for old BIOSes

void        FormatExtendedDrive(void* driveAndPartition); // F: and the ones after it. The number of the partition is in the 4 high bits.
void        WritePartitionTable(void* drive);             // Without formatting

#endif
