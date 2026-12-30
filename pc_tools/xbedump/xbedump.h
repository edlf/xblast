// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef XBEDUMP_XBEDUMP_H_
#define XBEDUMP_XBEDUMP_H_

#include "signature.h"
#include "xbestructure.h"
#include <stdbool.h>
#include <stdint.h>

// What was asked for on the command line
typedef struct {
    // What to show
    bool    showHeader;
    bool    showCertificate;
    bool    showSections;
    bool    showLibraries;
    bool    showXbgs; // The keys, for a configuration file. Nothing else is shown with them.

    // What to do
    bool    check;
    bool    showDetails; // Of the check
    bool    write;       // To out.xbe, with the right hashes
    bool    sign;        // Before it's written
    KeyType key;
} Options;

// The XBE is loaded as it is in the file. Its headers have the addresses it gets in the memory of the Xbox.
static inline void* getHeaderData(XBE_HEADER* header, uint32_t address) {
    return (uint8_t*)header + (int32_t)(address - header->BaseAddress);
}

void showXBE(XBE_HEADER* header, const Options* options);
void showXbgs(XBE_HEADER* header);

// Also corrects and signs it, if the options say so
void checkXBE(XBE_HEADER* header, const Options* options);

#endif /* XBEDUMP_XBEDUMP_H_ */
