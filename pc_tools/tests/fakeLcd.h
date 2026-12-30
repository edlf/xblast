// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef TESTS_FAKELCD_H_
#define TESTS_FAKELCD_H_

#include <stdbool.h>
#include <stdint.h>

// An HD44780, connected like on a real modchip
typedef struct {
    uint8_t  pins, command; // The last values of the ports
    bool     is4Bit, hasHighNibble;
    bool     isExtended; // The commands have another meaning
    uint8_t  highNibble;
    uint8_t  address;
    char     memory[128];
    uint32_t readyTime;
    uint32_t earlyCount; // What it got while it was still busy
} FakeLcd;

extern FakeLcd  fakeLcd;
extern uint32_t fakeLcdTime; // In us, to know if it's still busy

void            resetFakeLcd(void); // As if it was just turned on
void            fakeLcdWrite(uint16_t port, uint8_t value);

#endif /* TESTS_FAKELCD_H_ */
