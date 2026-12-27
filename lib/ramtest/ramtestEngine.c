/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#include "ramtestEngine.h"

#define CHUNK_SIZE    (1024 * 1024) // Progress is reported after each chunk
#define MARCH_SWEEPS  6
#define BACKGROUNDS   6
#define RANDOM_SWEEPS 4
#define RANDOM_SEED   0x5AFEB055

// Hooks to run the engine against simulated faulty RAM
#ifndef RAMTEST_READ
#define RAMTEST_READ(address)         (*(volatile uint32_t *)(address))
#define RAMTEST_WRITE(address, value) (*(volatile uint32_t *)(address) = (value))
#define RAMTEST_FLUSH_CACHE()         asm volatile("wbinvd" : : : "memory")
#endif

typedef struct {
    const RamRange *ranges;
    uint32_t        rangeCount;
    uint32_t        chips;
    RamTestResult  *result;
    uint32_t        step;
    uint32_t        done;
    uint32_t        total;
} RamTestRun;

static void recordFault(RamTestResult *result, uint32_t address, uint32_t expected, uint32_t actual) {
    uint32_t *chipErrors = &result->chipErrors[(address / RAMTEST_SEGMENT_SIZE) % RAMTEST_SEGMENTS][(address >> 4) % RAMTEST_CHIPS];

    if (result->errors != UINT32_MAX) {
        result->errors++;
    }
    if (*chipErrors != UINT32_MAX) {
        (*chipErrors)++;
    }
    if (result->faultCount < RAMTEST_LOG_SIZE) {
        RamFault *fault = &result->faults[result->faultCount];
        for (uint32_t i = 0; i < result->faultCount; i++) {
            if (result->faults[i].address == address) {
                return; // A bad cell fails many times, once is enough in the log
            }
        }
        fault->address  = address;
        fault->expected = expected;
        fault->actual   = actual;
        result->faultCount++;
    }
}

static bool isSkipped(const RamTestRun *run, uint32_t address) {
    return (run->chips & (1 << ((address >> 4) % RAMTEST_CHIPS))) == 0;
}

static bool chunkDone(RamTestRun *run) {
    run->done++;
    return ramtestProgress(run->step, run->done, run->total, run->result);
}

static uint32_t chunkCount(const RamRange *range) {
    return (range->end - range->start + CHUNK_SIZE - 1) / CHUNK_SIZE;
}

static uint32_t chunkEnd(const RamRange *range, uint32_t start) {
    return (range->end - start > CHUNK_SIZE) ? start + CHUNK_SIZE : range->end;
}

// One March element going up: check every word if asked to, then write its new value
static bool sweepUp(RamTestRun *run, bool check, uint32_t expected, bool write, uint32_t value) {
    for (uint32_t i = 0; i < run->rangeCount; i++) {
        const RamRange *range   = &run->ranges[i];
        uint32_t        address = range->start;

        while (address < range->end) {
            uint32_t end = chunkEnd(range, address);
            for (; address < end; address += 4) {
                if (isSkipped(run, address)) {
                    continue;
                }
                if (check) {
                    uint32_t actual = RAMTEST_READ(address);
                    if (actual != expected) {
                        recordFault(run->result, address, expected, actual);
                    }
                }
                if (write) {
                    RAMTEST_WRITE(address, value);
                }
            }
            if (chunkDone(run)) {
                return true;
            }
        }
    }
    // The next sweep has to read from the RAM chips, not from the cache
    RAMTEST_FLUSH_CACHE();
    return false;
}

// One March element going down: check every word, then write its new value
static bool sweepDown(RamTestRun *run, uint32_t expected, uint32_t value) {
    for (uint32_t i = run->rangeCount; i > 0; i--) {
        const RamRange *range   = &run->ranges[i - 1];
        uint32_t        address = range->end;

        while (address > range->start) {
            uint32_t end = (address - range->start > CHUNK_SIZE) ? address - CHUNK_SIZE : range->start;
            while (address > end) {
                uint32_t actual;
                address -= 4;
                if (isSkipped(run, address)) {
                    continue;
                }
                actual = RAMTEST_READ(address);
                if (actual != expected) {
                    recordFault(run->result, address, expected, actual);
                }
                RAMTEST_WRITE(address, value);
            }
            if (chunkDone(run)) {
                return true;
            }
        }
    }
    RAMTEST_FLUSH_CACHE();
    return false;
}

// March C-, finds stuck bits, transition faults, address faults and coupling between cells
static bool marchTest(RamTestRun *run, uint32_t data) {
    return sweepUp(run, false, 0, true, data) ||
           sweepUp(run, true, data, true, ~data) ||
           sweepUp(run, true, ~data, true, data) ||
           sweepDown(run, data, ~data) ||
           sweepDown(run, ~data, data) ||
           sweepUp(run, true, data, false, 0);
}

static bool randomSweep(RamTestRun *run, bool write, uint32_t invert) {
    uint32_t random = RANDOM_SEED;

    for (uint32_t i = 0; i < run->rangeCount; i++) {
        const RamRange *range   = &run->ranges[i];
        uint32_t        address = range->start;

        while (address < range->end) {
            uint32_t end = chunkEnd(range, address);
            for (; address < end; address += 4) {
                uint32_t data = random ^ invert;
                if (isSkipped(run, address)) {
                    // Nothing to do, but the next word still gets its own random data
                } else if (write) {
                    RAMTEST_WRITE(address, data);
                } else {
                    uint32_t actual = RAMTEST_READ(address);
                    if (actual != data) {
                        recordFault(run->result, address, data, actual);
                    }
                }
                // xorshift32
                random ^= random << 13;
                random ^= random >> 17;
                random ^= random << 5;
            }
            if (chunkDone(run)) {
                return true;
            }
        }
    }
    RAMTEST_FLUSH_CACHE();
    return false;
}

bool ramtestRun(const RamRange *ranges, uint32_t rangeCount, uint32_t chips, uint32_t holdMs, RamTestResult *result) {
    // Together these put every pair of bits in a word in all four combinations
    const uint32_t backgrounds[BACKGROUNDS] = {0x00000000, 0x55555555, 0x33333333, 0x0F0F0F0F, 0x00FF00FF, 0x0000FFFF};
    RamTestRun     run;

    run.ranges     = ranges;
    run.rangeCount = rangeCount;
    run.chips      = chips;
    run.result     = result;
    run.step       = 0;
    run.done       = 0;
    run.total      = 0;
    for (uint32_t i = 0; i < rangeCount; i++) {
        run.total += chunkCount(&ranges[i]);
    }
    run.total *= BACKGROUNDS * MARCH_SWEEPS + RANDOM_SWEEPS;

    for (; run.step < BACKGROUNDS; run.step++) {
        if (marchTest(&run, backgrounds[run.step])) {
            return true;
        }
    }

    // Random data toggles the bus on every access. Leaving it alone for a while finds cells that lose their charge.
    for (uint32_t i = 0; i < 2; i++) {
        uint32_t invert = i ? 0xFFFFFFFF : 0;
        if (randomSweep(&run, true, invert)) {
            return true;
        }
        run.step++;
        if ((holdMs && ramtestHold(holdMs)) || randomSweep(&run, false, invert)) {
            return true;
        }
        run.step++;
    }
    return false;
}

uint32_t ramtestFindMirroredChips(uint32_t buffer, uint32_t startOffset, uint32_t endOffset) {
    uint32_t mirrored = 0;

    for (uint32_t offset = startOffset; offset < endOffset; offset += RAMTEST_SEGMENT_SIZE) {
        for (uint32_t address = buffer; address < buffer + 64; address += 4) {
            RAMTEST_WRITE(address, address ^ 0xA5A5A5A5);
        }
        RAMTEST_FLUSH_CACHE();
        for (uint32_t address = buffer; address < buffer + 64; address += 4) {
            RAMTEST_WRITE(address + offset, ~(address ^ 0xA5A5A5A5));
        }
        RAMTEST_FLUSH_CACHE();
        for (uint32_t address = buffer; address < buffer + 64; address += 4) {
            if (RAMTEST_READ(address) != (address ^ 0xA5A5A5A5)) {
                mirrored |= 1 << ((address >> 4) % RAMTEST_CHIPS);
            }
        }
    }
    return mirrored;
}
