// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef SIMULATOR_PC_H_
#define SIMULATOR_PC_H_

#include "shared.h"
#include <stdbool.h>
#include <stdint.h>

// What comes from the PC, with the functions of pc_tools/tests/host.h. Its headers can't be used together with the
// firmware's.

extern Shared* shared;

void           runXBlastOS(void); // In hardware.c

void           pcMapMemory(uint32_t address, uint32_t size); // At that address, filled with 0
uint64_t       pcGetTime(void);                              // In us
void           pcSleep(void);                                // About 1 ms
bool           pcOpenDrive(uint64_t size);                   // Returns true if it's a new one

// In the folder of the simulator. Loading returns false if there's none, or with the option --new.
bool           pcLoad(const char* name, void* data, uint32_t size);
void           pcSave(const char* name, const void* data, uint32_t size);

// From the folder of the source code. Returns the size, 0 if it can't be read.
uint32_t       pcReadSource(const char* name, void* data, uint32_t maxSize);

void           pcExit(int code) __attribute__((noreturn)); // EXIT_

#endif /* SIMULATOR_PC_H_ */
