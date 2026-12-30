// SPDX-License-Identifier: GPL-2.0-or-later

#include "BootInterrupts.h"
#include "fakes.h"
#include "ioports.h"
#include "lib/cromwell/cromSystem.h"
#include "lib/time/timeManagement.h"
#include "stdlib.h"
#include "tests.h"

static uint32_t ticks; // Of the ACPI timer

static uint32_t readTimer(uint16_t port) {
    CHECK(port == 0x8008);
    return ticks++;
}

// The main loop. Interrupts go on in the meantime.
static uint8_t passTime(void) {
    BIOS_TICK_COUNT++;
    return true;
}

// The makefile hides everything defined here from the other tests, they have their own clock
#define IoInputDword readTimer
#define cromwellLoop passTime
#define rand         testedRand
#include "lib/misc/rand.c"
#include "lib/time/timeManagement.c"

// In us
static uint32_t getDuration(uint32_t start) {
    return (uint64_t)(ticks - start) * 1000 / 3375;
}

static void testWaiting(void) {
    // The timer starts again from 0 during the last ones
    static const uint32_t starts[] = {0, 1234567, 0xFFFFFFFF - 2, 0xFFFFFFFF - 100000};

    startTest("Time: waiting");
    for (int i = 0; i < sizeof(starts) / sizeof(starts[0]); i++) {
        for (uint32_t us = 1; us < 500000; us = us * 3 + 1) {
            ticks = starts[i];
            wait_us_blocking(us);
            CHECK(getDuration(starts[i]) >= us && getDuration(starts[i]) <= us + 1);
        }
        for (uint32_t ms = 1; ms < 500; ms = ms * 3 + 1) {
            ticks = starts[i];
            wait_ms_blocking(ms);
            CHECK(getDuration(starts[i]) >= ms * 1000 && getDuration(starts[i]) <= ms * 1000 + 1);
        }

        BIOS_TICK_COUNT = starts[i];
        wait_ms(200);
        CHECK(BIOS_TICK_COUNT - starts[i] == 200 && getElapsedTimeSince(starts[i]) == 200);
    }
    CHECK(getTicksForUS(1000000) == 3375000 && getTicksForUS(65535) == 221180);
    BIOS_TICK_COUNT = 0;
}

static void testRandom(void) {
    static uint8_t isUsed[1024];
    int            counts[16] = {0}, usedCount = 0;

    startTest("Time: random numbers");
    ticks = 0;
    for (int i = 0; i < 100000; i++) {
        const int value = testedRand();

        CHECK(value >= 0);
        counts[value % 16]++;
        if (isUsed[value >> 21] == false) {
            isUsed[value >> 21] = true;
            usedCount++;
        }
    }
    CHECK(usedCount == sizeof(isUsed));
    for (int i = 0; i < 16; i++) {
        CHECK(counts[i] > 5900 && counts[i] < 6600); // Close to 6250
    }
}

void testTime(void) {
    testWaiting();
    testRandom();
}
