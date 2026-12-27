/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#include "BootFATX.h"
#include "iso_fs.h"

bool openFlashDisc(const int cdromId, ISODisc *disc);
void FlashBiosFromHDD(FATXPartition *partition, const DirEntry *file);
void FlashBiosFromCD(const ISODisc *disc, const DirEntry *file);

void enableNetflash(void *flashType);
void enableWebupdate(void *whatever);

void FlashFooter(void);
