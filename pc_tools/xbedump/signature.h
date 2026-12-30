// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef XBEDUMP_SIGNATURE_H_
#define XBEDUMP_SIGNATURE_H_

#include "xbestructure.h"
#include <stdbool.h>
#include <stdint.h>

typedef enum {
    Key_Microsoft, // Can only check signatures, the private key isn't known
    Key_Test,      // For tests only, no Xbox accepts it
    Key_Habibi     // Accepted by most modified BIOSes
} KeyType;

// To call first, for everything else here
void     selectKey(KeyType type);

// These addresses in the header are XORed with a part of the key
uint32_t getEntryPointKey(void);
uint32_t getKernelThunkKey(void);
void     changeAddressKeys(XBE_HEADER* header); // From the Microsoft key to the selected one

// SHA-1 of the length and the data, as the Xbox does it
void     hashData(uint8_t hash[20], const uint8_t* data, uint32_t length);

void     signHeaders(XBE_HEADER* header);
bool     isSignatureValid(const XBE_HEADER* header);
void     printSignatureDetails(const XBE_HEADER* header);

#endif /* XBEDUMP_SIGNATURE_H_ */
