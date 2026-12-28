// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef LIB_MISC_BOOTLIBRARY_H_
#define LIB_MISC_BOOTLIBRARY_H_

#include <stdint.h>

void BootPciInterruptEnable(void);
void MemoryManagementInitialization(void* pvStartAddress, uint32_t dwTotalMemoryAllocLength);

#endif /* LIB_MISC_BOOTLIBRARY_H_ */
