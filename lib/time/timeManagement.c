// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * timeManagement.c
 *
 *  Created on: Aug 7, 2016
 *      Author: bennyboy
 */

#include "timeManagement.h"
#include "BootInterrupts.h"
#include "ioports.h"
#include "lib/cromwell/cromSystem.h"
#include <limits.h>
#include <stdbool.h>

static uint32_t        currentHeldTime_ms = 0;

static inline uint32_t getPITCount(void) {
    return BIOS_TICK_COUNT;
}

static inline uint32_t getAPICCount(void) {
    return IoInputDword(TIMER_PORT);
}

void wait_us_blocking(uint32_t ticks) {
    /*
              32 Bit range = 1200 sec ! => 20 min
            1. sec = 0x369E99
            1 ms =  3579,545

    */
    uint32_t COUNT_start;
    uint32_t temp;
    uint32_t COUNT_TO;
    uint32_t HH;

    // Maximum Input range
    if (ticks > (1200 * 1000)) {
        ticks = 1200 * 1000;
    }

    COUNT_TO    = (uint32_t)((float)(ticks * 3.579545));
    COUNT_start = getAPICCount();

    while (1) {
        HH   = getAPICCount();
        temp = HH - COUNT_start;

        // We reached the counter
        if (temp > COUNT_TO) {
            break;
        }
    };
}

void wait_ms_blocking(uint32_t ticks) {
    /*
              32 Bit range = 1200 sec ! => 20 min
            1. sec = 0x369E99
            1 ms =  3579,545

    */
    uint32_t COUNT_start;
    uint32_t temp;
    uint32_t COUNT_TO;
    uint32_t HH;

    // Maximum Input range
    if (ticks > (1200 * 1000)) {
        ticks = 1200 * 1000;
    }

    COUNT_TO    = (uint32_t)((float)(ticks * 3579.545));
    COUNT_start = getAPICCount();

    while (1) {
        HH   = getAPICCount();
        temp = HH - COUNT_start;

        // We reached the counter
        if (temp > COUNT_TO) {
            break;
        }
    };
}

void wait_ms(uint32_t waitTime_ms) {
    bool           rolloverOccured = false;
    const uint32_t startTime       = currentHeldTime_ms;

    while (cromwellLoop()) {
        if (currentHeldTime_ms >= (startTime + waitTime_ms)) {
            break;
        }

        if (currentHeldTime_ms == 0 && startTime != 0 && rolloverOccured == false) {
            rolloverOccured = true;
            waitTime_ms += (UINT_MAX - startTime);
        }
    }
}

void updateTime(void) {
    currentHeldTime_ms = getPITCount();
}

uint32_t getMS(void) {
    return currentHeldTime_ms;
}

uint32_t getUS(void) {
    return (uint32_t)((float)(getAPICCount() / 3.579545));
}

uint32_t getElapsedTimeSince(uint32_t startValue_ms) {
    return currentHeldTime_ms - startValue_ms;
}

uint32_t getElapseMicroSecondsSince(uint32_t startValue_us) {
    uint32_t currentTime = getUS();
    if (startValue_us > currentTime) // rollover
    {
        currentTime += (UINT_MAX - startValue_us);
        startValue_us = 0;
    }
    return currentTime - startValue_us;
}

// To accomodate lwip
uint32_t sys_now(void) {
    return getMS();
}

uint32_t getRandSeed(void) {
    return getAPICCount();
}
