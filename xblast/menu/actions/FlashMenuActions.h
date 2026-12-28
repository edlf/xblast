#ifndef _FLASHMENUACTIONS_H_
#define _FLASHMENUACTIONS_H_
/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

void flashFromHDD(void* unused);
void flashFromCD(void* cdromId);
void dumpBank(void* bank);
void eraseBank(void* bank);

void enableNetflash(void* flashType);

void FlashFooter(void);

#endif
