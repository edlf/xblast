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
#include "lib/misc/backgroundTasks.h"

uint32_t getTimerTicks(void) {
    return IoInputDword(TIMER_PORT);
}

uint32_t getTicksForUS(uint32_t us) {
    return us * TIMER_TICKS_PER_MS / 1000;
}

static void waitTicks(uint32_t ticks) {
    const uint32_t start = getTimerTicks();

    while (getTimerTicks() - start <= ticks)
        ;
}

void wait_us_blocking(uint32_t us) {
    waitTicks(getTicksForUS(us));
}

void wait_ms_blocking(uint32_t ms) {
    waitTicks(ms * TIMER_TICKS_PER_MS);
}

void wait_ms(uint32_t ms) {
    const uint32_t start = getMS();

    while (true) {
        runBackgroundTasks();
        if (getElapsedTimeSince(start) >= ms) {
            break;
        }
    }
}

uint32_t getMS(void) {
    return BIOS_TICK_COUNT;
}

uint32_t getElapsedTimeSince(uint32_t startValue_ms) {
    return getMS() - startValue_ms;
}

// To accomodate lwip
uint32_t sys_now(void) {
    return getMS();
}
