// SPDX-License-Identifier: GPL-2.0-or-later

#include "ramtestEngine.h"

#define MARCH_SWEEPS  6
#define BACKGROUNDS   6
#define RANDOM_SWEEPS 4
#define RANDOM_SEED   0x5AFEB055

// pc_tools/tests/testRamTest.c has its own, to run this on simulated RAM with faults
#ifndef RAMTEST_READ
#define CHUNK_SIZE                    (1024 * 1024) // Progress is reported after each chunk
#define RAMTEST_READ(address)         (*(volatile uint32_t*)(address))
#define RAMTEST_WRITE(address, value) (*(volatile uint32_t*)(address) = (value))
#define RAMTEST_FLUSH_CACHE()         asm volatile("wbinvd" : : : "memory")
#endif

// 16 bytes of the first chip, 16 bytes of the second one...
#define CHIP_BYTES 16

// For what runs for every word. A function call there makes the test about a third slower, and -Os prefers those.
#define ALWAYS_INLINE inline __attribute__((always_inline))

typedef struct {
    const RamRange* ranges;
    uint32_t        chunkCount; // In all ranges
    uint32_t        chips;
    RamTestResult*  result;
    uint32_t        step;
    uint32_t        done; // In chunks, for all sweeps together
    uint32_t        total;
} RamTestRun;

static ALWAYS_INLINE uint32_t getChip(uint32_t address) {
    return (address / CHIP_BYTES) % RAMTEST_CHIPS;
}

static ALWAYS_INLINE bool isTested(const RamTestRun* run, uint32_t address) {
    return (run->chips & (1 << getChip(address))) != 0;
}

// Results

static bool isInLog(const RamTestResult* result, uint32_t address) {
    for (uint32_t i = 0; i < result->faultCount; i++) {
        if (result->faults[i].address == address) {
            return true;
        }
    }
    return false;
}

static void recordFault(RamTestResult* result, uint32_t address, uint32_t expected, uint32_t actual) {
    uint32_t* chipErrors = &result->chipErrors[(address / RAMTEST_SEGMENT_SIZE) % RAMTEST_SEGMENTS][getChip(address)];

    // They stay at the highest number instead of starting again from 0
    if (result->errors != UINT32_MAX) {
        result->errors++;
    }
    if (*chipErrors != UINT32_MAX) {
        (*chipErrors)++;
    }

    // A bad cell fails many times, once is enough in the log
    if (result->faultCount < RAMTEST_LOG_SIZE && isInLog(result, address) == false) {
        RamFault* fault = &result->faults[result->faultCount];
        fault->address  = address;
        fault->expected = expected;
        fault->actual   = actual;
        result->faultCount++;
    }
}

static ALWAYS_INLINE void checkWord(const RamTestRun* run, uint32_t address, uint32_t expected) {
    const uint32_t actual = RAMTEST_READ(address);

    if (actual != expected) {
        recordFault(run->result, address, expected, actual);
    }
}

// Chunks

static uint32_t countChunks(const RamRange* range) {
    return (range->end - range->start + CHUNK_SIZE - 1) / CHUNK_SIZE;
}

// The chunks of all ranges, one after the other. The last one of a range can be smaller.
static RamRange getChunk(const RamTestRun* run, uint32_t index) {
    const RamRange* range = run->ranges;
    RamRange        chunk;

    while (index >= countChunks(range)) {
        index -= countChunks(range);
        range++;
    }

    chunk.start = range->start + index * CHUNK_SIZE;
    chunk.end   = range->end;
    if (range->end - chunk.start > CHUNK_SIZE) {
        chunk.end = chunk.start + CHUNK_SIZE;
    }
    return chunk;
}

static bool chunkDone(RamTestRun* run) {
    run->done++;
    return ramtestProgress(run->step, run->done, run->total, run->result);
}

// Sweeps. Each one goes over all of the RAM once, up from the lowest address or down from the highest one.
// At the end they empty the cache, so that the next one reads from the RAM chips.
// These and the tests below return true if they were asked to stop.

static bool writeUp(RamTestRun* run, uint32_t value) {
    for (uint32_t i = 0; i < run->chunkCount; i++) {
        const RamRange chunk = getChunk(run, i);

        for (uint32_t address = chunk.start; address < chunk.end; address += 4) {
            if (isTested(run, address)) {
                RAMTEST_WRITE(address, value);
            }
        }
        if (chunkDone(run)) {
            return true;
        }
    }
    RAMTEST_FLUSH_CACHE();
    return false;
}

static bool checkUp(RamTestRun* run, uint32_t expected) {
    for (uint32_t i = 0; i < run->chunkCount; i++) {
        const RamRange chunk = getChunk(run, i);

        for (uint32_t address = chunk.start; address < chunk.end; address += 4) {
            if (isTested(run, address)) {
                checkWord(run, address, expected);
            }
        }
        if (chunkDone(run)) {
            return true;
        }
    }
    RAMTEST_FLUSH_CACHE();
    return false;
}

// Checks a word and writes its new value before going to the next one
static bool checkAndWriteUp(RamTestRun* run, uint32_t expected, uint32_t newValue) {
    for (uint32_t i = 0; i < run->chunkCount; i++) {
        const RamRange chunk = getChunk(run, i);

        for (uint32_t address = chunk.start; address < chunk.end; address += 4) {
            if (isTested(run, address)) {
                checkWord(run, address, expected);
                RAMTEST_WRITE(address, newValue);
            }
        }
        if (chunkDone(run)) {
            return true;
        }
    }
    RAMTEST_FLUSH_CACHE();
    return false;
}

static bool checkAndWriteDown(RamTestRun* run, uint32_t expected, uint32_t newValue) {
    for (uint32_t i = run->chunkCount; i > 0; i--) {
        const RamRange chunk = getChunk(run, i - 1);

        for (uint32_t address = chunk.end; address > chunk.start; address -= 4) {
            const uint32_t word = address - 4;
            if (isTested(run, word)) {
                checkWord(run, word, expected);
                RAMTEST_WRITE(word, newValue);
            }
        }
        if (chunkDone(run)) {
            return true;
        }
    }
    RAMTEST_FLUSH_CACHE();
    return false;
}

// xorshift32
static ALWAYS_INLINE uint32_t nextRandom(uint32_t random) {
    random ^= random << 13;
    random ^= random >> 17;
    random ^= random << 5;
    return random;
}

// Every word has its own random number, also the ones that aren't tested. All bits of it are inverted if invert is
// 0xFFFFFFFF.
static bool writeRandom(RamTestRun* run, uint32_t invert) {
    uint32_t random = RANDOM_SEED;

    for (uint32_t i = 0; i < run->chunkCount; i++) {
        const RamRange chunk = getChunk(run, i);

        for (uint32_t address = chunk.start; address < chunk.end; address += 4) {
            if (isTested(run, address)) {
                RAMTEST_WRITE(address, random ^ invert);
            }
            random = nextRandom(random);
        }
        if (chunkDone(run)) {
            return true;
        }
    }
    RAMTEST_FLUSH_CACHE();
    return false;
}

static bool checkRandom(RamTestRun* run, uint32_t invert) {
    uint32_t random = RANDOM_SEED;

    for (uint32_t i = 0; i < run->chunkCount; i++) {
        const RamRange chunk = getChunk(run, i);

        for (uint32_t address = chunk.start; address < chunk.end; address += 4) {
            if (isTested(run, address)) {
                checkWord(run, address, random ^ invert);
            }
            random = nextRandom(random);
        }
        if (chunkDone(run)) {
            return true;
        }
    }
    RAMTEST_FLUSH_CACHE();
    return false;
}

// Tests

// March C-, finds stuck bits, transition faults, address faults and coupling between cells
static bool marchTest(RamTestRun* run, uint32_t data) {
    if (writeUp(run, data) ||
        checkAndWriteUp(run, data, ~data) ||
        checkAndWriteUp(run, ~data, data) ||
        checkAndWriteDown(run, data, ~data) ||
        checkAndWriteDown(run, ~data, data) ||
        checkUp(run, data)) {
        return true;
    }
    run->step++;
    return false;
}

// Random data toggles the bus on every access. Leaving it alone for a while finds cells that lose their charge.
static bool randomTest(RamTestRun* run, uint32_t invert, uint32_t holdMs) {
    if (writeRandom(run, invert)) {
        return true;
    }
    run->step++;
    if (holdMs > 0 && ramtestHold(holdMs)) {
        return true;
    }
    if (checkRandom(run, invert)) {
        return true;
    }
    run->step++;
    return false;
}

bool ramtestRun(const RamRange* ranges, uint32_t rangeCount, uint32_t chips, uint32_t holdMs, RamTestResult* result) {
    // Together these put every pair of bits in a word in all four combinations
    const uint32_t backgrounds[BACKGROUNDS] = {0x00000000, 0x55555555, 0x33333333, 0x0F0F0F0F, 0x00FF00FF, 0x0000FFFF};
    RamTestRun     run;

    run.ranges     = ranges;
    run.chunkCount = 0;
    for (uint32_t i = 0; i < rangeCount; i++) {
        run.chunkCount += countChunks(&ranges[i]);
    }
    run.chips  = chips;
    run.result = result;
    run.step   = 0;
    run.done   = 0;
    run.total  = run.chunkCount * (BACKGROUNDS * MARCH_SWEEPS + RANDOM_SWEEPS);

    for (uint32_t i = 0; i < BACKGROUNDS; i++) {
        if (marchTest(&run, backgrounds[i])) {
            return true;
        }
    }
    return randomTest(&run, 0, holdMs) || randomTest(&run, 0xFFFFFFFF, holdMs);
}

// Different for each word, so that a chip that answers for another address is noticed
static uint32_t getPattern(uint32_t address) {
    return address ^ 0xA5A5A5A5;
}

uint32_t ramtestFindMirroredChips(uint32_t buffer, uint32_t startOffset, uint32_t endOffset) {
    const uint32_t bufferEnd = buffer + RAMTEST_CHIPS * CHIP_BYTES;
    uint32_t       mirrored  = 0;

    for (uint32_t offset = startOffset; offset < endOffset; offset += RAMTEST_SEGMENT_SIZE) {
        for (uint32_t address = buffer; address < bufferEnd; address += 4) {
            RAMTEST_WRITE(address, getPattern(address));
        }
        RAMTEST_FLUSH_CACHE();
        for (uint32_t address = buffer; address < bufferEnd; address += 4) {
            RAMTEST_WRITE(address + offset, ~getPattern(address));
        }
        RAMTEST_FLUSH_CACHE();
        for (uint32_t address = buffer; address < bufferEnd; address += 4) {
            if (RAMTEST_READ(address) != getPattern(address)) {
                mirrored |= 1 << getChip(address);
            }
        }
    }
    return mirrored;
}
