// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef _FLASHMENUACTIONS_H_
#define _FLASHMENUACTIONS_H_

void flashFromHDD(void* unused);
void flashFromCD(void* cdromId);
void dumpBank(void* bank);
void eraseBank(void* bank);

void enableNetflash(void* flashType);
void openFTPServer(void* unused);

void FlashFooter(void);

#endif
