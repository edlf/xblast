// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef TESTS_HOST_H_
#define TESTS_HOST_H_

#include <stdbool.h>
#include <stdint.h>

// What comes from the PC. Its headers can't be used together with the firmware's.

void hostPrint(const char* text);
void hostAllowConstantWrites(void);     // Like on the Xbox. FATXFindFile() does it with the path it gets.
void hostMissing(const char* function); // Ends the program

// A drive, kept in a temporary file that only uses the space of what has been written.
void hostNewDisk(void);
bool hostReadDisk(uint64_t offset, void* buffer, uint32_t size);
bool hostWriteDisk(uint64_t offset, const void* buffer, uint32_t size);

#endif /* TESTS_HOST_H_ */
