/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#ifndef LIB_MISC_BOOTLIBRARY_H_
#define LIB_MISC_BOOTLIBRARY_H_

#include <stdint.h>

void BootPciInterruptEnable(void);
void MemoryManagementInitialization(void* pvStartAddress, uint32_t dwTotalMemoryAllocLength);

#endif /* LIB_MISC_BOOTLIBRARY_H_ */
