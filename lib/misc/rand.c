// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * rand.c
 *
 *  Created on: Jan 11, 2017
 *      Author: cromwelldev
 */

#include "lib/time/timeManagement.h"
#include "stdlib.h"
#include <stdint.h>

// Good enough for the network, not for secrets
int rand(void) {
    static uint32_t state;
    uint32_t        value;

    state += getTimerTicks() | 1; // Never the same one twice in a row

    // Each bit of the state changes about half of the result
    value = state;
    value = (value ^ value >> 16) * 0x45D9F3B;
    value = (value ^ value >> 16) * 0x45D9F3B;
    value = value ^ value >> 16;

    return value & RAND_MAX;
}
