// SPDX-License-Identifier: GPL-2.0-or-later

#include "string.h"
#include "tests.h"

// The RAM test, on simulated RAM with a fault

static uint32_t readRam(uint32_t address);
static void     writeRam(uint32_t address, uint32_t value);
static void     emptyCache(void);

#define CHUNK_SIZE                    4096
#define RAMTEST_READ(address)         readRam(address)
#define RAMTEST_WRITE(address, value) writeRam(address, value)
#define RAMTEST_FLUSH_CACHE()         emptyCache()
#include "lib/ramtest/ramtestEngine.c"

#define MB (1024 * 1024)

// Two ranges with a gap. The first one goes over the 128MB, where the third segment starts. None is a multiple of a chunk.
#define RAM_START (128 * MB - 0x1800)
#define RAM_END   (RAM_START + 0x6000)

static const RamRange ranges[] = {
    {         RAM_START, RAM_START + 0x2410},
    {RAM_START + 0x3000,     RAM_END - 0x20}
};

#define RANGE_COUNT 2
#define CHUNK_COUNT (3 + 3)
#define WORD_COUNT  ((0x2410 + 0x2FE0) / 4)
#define SWEEP_COUNT 40
#define HOLD_MS     1234

typedef enum {
    NO_FAULT,
    STUCK,         // The bit always has the value
    CANT_CHANGE,   // The bit can't change to the value
    SAME_CELL,     // The address uses the word of the other one
    COUPLED,       // When the bit changes to the value, the one at the other address gets otherValue
    COUPLED_FLIPS, // The same, but the other one is inverted
    LOSES_CHARGE   // The bit goes to the value when the RAM isn't used for a while
} FaultKind;

static struct {
    FaultKind kind;
    uint32_t  address;
    uint32_t  otherAddress;
    uint32_t  bit;
    bool      value;
    bool      otherValue;
} fault;

static uint32_t      ram[(RAM_END - RAM_START) / 4];
static uint32_t      accessCount, wrongAccessCount, flushCount;
static uint32_t      testedChips;

static uint32_t      progressCount, stopAtProgress; // 0 for never
static uint32_t      holdCount, stopAtHold;
static uint32_t      lastStep;
static bool          isProgressWrong;
static uint32_t      accessesAtStop;

static RamTestResult result;

// Simulated RAM

static bool          isInRanges(uint32_t address) {
    for (int i = 0; i < RANGE_COUNT; i++) {
        if (address >= ranges[i].start && address < ranges[i].end) {
            return true;
        }
    }
    return false;
}

static uint32_t* getWord(uint32_t address) {
    if (fault.kind == SAME_CELL && address == fault.address) {
        address = fault.otherAddress;
    }
    return &ram[(address - RAM_START) / 4];
}

static void setBit(uint32_t* word, bool value) {
    *word = value ? *word | fault.bit : *word & ~fault.bit;
}

// For ramtestFindMirroredChips(): 64 bytes in every 64MB. The first 64MB answer for the chips that are missing above.
#define MIRROR_BUFFER 0x1040

static uint32_t  mirrorRam[4][16];
static bool      isMirrorTest;
static uint32_t  missingChips;

static uint32_t* getMirrorWord(uint32_t address) {
    const uint32_t offset  = address % (64 * MB) - MIRROR_BUFFER;
    uint32_t       segment = address / (64 * MB);

    if (offset >= 64 || segment > 3) {
        wrongAccessCount++;
        return &mirrorRam[0][0];
    }
    if (missingChips & (1 << (offset / 16))) {
        segment = 0;
    }
    return &mirrorRam[segment][offset / 4];
}

static bool isAllowed(uint32_t address) {
    const uint32_t chip = (address >> 4) & 3;

    accessCount++;
    if (address % 4 != 0 || isInRanges(address) == false || (testedChips & (1 << chip)) == 0) {
        wrongAccessCount++;
        return false;
    }
    return true;
}

static uint32_t readRam(uint32_t address) {
    if (isMirrorTest) {
        return *getMirrorWord(address);
    }
    if (isAllowed(address) == false) {
        return 0;
    }
    return *getWord(address);
}

static void writeRam(uint32_t address, uint32_t value) {
    uint32_t*  word;
    const bool newBit = (value & fault.bit) != 0;
    bool       isChanged;

    if (isMirrorTest) {
        *getMirrorWord(address) = value;
        return;
    }
    if (isAllowed(address) == false) {
        return;
    }

    word      = getWord(address);
    isChanged = (*word & fault.bit) != (value & fault.bit);
    *word     = value;
    if (address != fault.address) {
        return;
    }

    if (fault.kind == STUCK) {
        setBit(word, fault.value);
    } else if (isChanged == false) {
        return;
    } else if (fault.kind == CANT_CHANGE && newBit == fault.value) {
        setBit(word, fault.value == false);
    } else if (fault.kind == COUPLED && newBit == fault.value) {
        setBit(getWord(fault.otherAddress), fault.otherValue);
    } else if (fault.kind == COUPLED_FLIPS && newBit == fault.value) {
        *getWord(fault.otherAddress) ^= fault.bit;
    }
}

static void emptyCache(void) {
    flushCount++;
}

// Called by the RAM test

bool ramtestProgress(uint32_t step, uint32_t done, uint32_t total, const RamTestResult* progressResult) {
    progressCount++;
    if (done != progressCount || total != CHUNK_COUNT * SWEEP_COUNT || step < lastStep || step >= RAMTEST_STEPS ||
        progressResult != &result) {
        isProgressWrong = true;
    }
    lastStep       = step;
    accessesAtStop = accessCount;
    return progressCount == stopAtProgress;
}

bool ramtestHold(uint32_t ms) {
    CHECK(ms == HOLD_MS);
    holdCount++;
    if (fault.kind == LOSES_CHARGE) {
        setBit(getWord(fault.address), fault.value);
    }
    accessesAtStop = accessCount;
    return holdCount == stopAtHold;
}

// The tests

static void reset(void) {
    memset(&fault, 0, sizeof(fault));
    memset(&result, 0, sizeof(result));
    testedChips    = RAMTEST_ALL_CHIPS;
    stopAtProgress = 0;
    stopAtHold     = 0;
}

static bool runTest(uint32_t holdMs) {
    for (uint32_t i = 0; i < sizeof(ram) / 4; i++) {
        ram[i] = i * 0x9E3779B9; // Something else than what the test writes
    }
    accessCount      = 0;
    wrongAccessCount = 0;
    flushCount       = 0;
    progressCount    = 0;
    holdCount        = 0;
    lastStep         = 0;
    isProgressWrong  = false;
    return ramtestRun(ranges, RANGE_COUNT, testedChips, holdMs, &result);
}

static void setFault(FaultKind kind, uint32_t address, uint32_t otherAddress, uint32_t bit, bool value) {
    reset();
    fault.kind         = kind;
    fault.address      = address;
    fault.otherAddress = otherAddress;
    fault.bit          = bit;
    fault.value        = value;
}

static uint32_t countChipErrors(void) {
    uint32_t count = 0;

    for (int segment = 0; segment < RAMTEST_SEGMENTS; segment++) {
        for (int chip = 0; chip < RAMTEST_CHIPS; chip++) {
            count += result.chipErrors[segment][chip];
        }
    }
    return count;
}

static void testGoodRam(void) {
    startTest("RAM test: good RAM");
    reset();
    CHECK(runTest(HOLD_MS) == false);
    CHECK(result.errors == 0 && result.faultCount == 0 && countChipErrors() == 0);
    CHECK(wrongAccessCount == 0);
    // Of the 6 sweeps with each background, 4 read and write, one only reads and one only writes
    CHECK(accessCount == WORD_COUNT * (6 * 10 + 4));
    CHECK(flushCount == SWEEP_COUNT);
    CHECK(progressCount == CHUNK_COUNT * SWEEP_COUNT && lastStep == RAMTEST_STEPS - 1 && isProgressWrong == false);
    CHECK(holdCount == 2);

    CHECK(runTest(0) == false);
    CHECK(result.errors == 0 && holdCount == 0);
}

// In each range at the first and last word, on both sides of the end of a chunk and of the 128MB
static const uint32_t addresses[] = {
    RAM_START, RAM_START + CHUNK_SIZE - 4, RAM_START + CHUNK_SIZE, 128 * MB - 4, 128 * MB, RAM_START + 0x2410 - 4,
    RAM_START + 0x3000, RAM_START + 0x4000, RAM_END - 0x24};

#define ADDRESS_COUNT (sizeof(addresses) / sizeof(addresses[0]))

static void checkFound(uint32_t address, uint32_t otherAddress) {
    CHECK(result.errors != 0 && result.faultCount != 0);
    CHECK(countChipErrors() == result.errors);
    for (uint32_t i = 0; i < result.faultCount; i++) {
        CHECK(result.faults[i].address == address || result.faults[i].address == otherAddress);
        CHECK((result.faults[i].expected ^ result.faults[i].actual) != 0);
    }
}

static void testBadBits(void) {
    startTest("RAM test: bad bits");
    for (uint32_t i = 0; i < ADDRESS_COUNT; i++) {
        for (uint32_t bit = 0; bit < 32; bit++) {
            for (int value = 0; value < 2; value++) {
                for (FaultKind kind = STUCK; kind <= CANT_CHANGE; kind++) {
                    setFault(kind, addresses[i], 0, 1u << bit, value);
                    CHECK(runTest(0) == false);
                    checkFound(addresses[i], addresses[i]);
                    // Only that word, and it's in the log once
                    CHECK(result.faultCount == 1);
                    CHECK((result.faults[0].expected ^ result.faults[0].actual) == 1u << bit);
                    CHECK(result.chipErrors[addresses[i] / (64 * MB)][(addresses[i] / 16) % 4] == result.errors);
                }
            }
        }
    }
}

// These need each word to be checked right before it's written, and sweeps in both directions. The March test alone has
// to find them, without help from the other backgrounds and the random data.
static bool runMarchTest(void) {
    RamTestRun run;

    memset(ram, 0x5A, sizeof(ram));
    memset(&run, 0, sizeof(run));
    run.ranges     = ranges;
    run.chunkCount = CHUNK_COUNT;
    run.chips      = RAMTEST_ALL_CHIPS;
    run.result     = &result;
    return marchTest(&run, 0);
}

static void testCoupledWords(void) {
    startTest("RAM test: words that change each other");
    for (uint32_t i = 0; i < ADDRESS_COUNT; i++) {
        for (uint32_t j = 0; j < ADDRESS_COUNT; j++) {
            if (i == j) {
                continue;
            }
            for (int value = 0; value < 2; value++) {
                setFault(COUPLED_FLIPS, addresses[i], addresses[j], 1 << 13, value);
                CHECK(runMarchTest() == false);
                checkFound(addresses[j], addresses[j]);

                for (int otherValue = 0; otherValue < 2; otherValue++) {
                    setFault(COUPLED, addresses[i], addresses[j], 1 << 13, value);
                    fault.otherValue = otherValue;
                    CHECK(runMarchTest() == false);
                    checkFound(addresses[j], addresses[j]);
                }
            }

            setFault(SAME_CELL, addresses[i], addresses[j], 0, 0);
            CHECK(runMarchTest() == false);
            checkFound(addresses[i], addresses[j]);
        }
    }
}

static void testLostCharge(void) {
    startTest("RAM test: bits that lose their charge");
    for (uint32_t i = 0; i < ADDRESS_COUNT; i++) {
        for (int value = 0; value < 2; value++) {
            setFault(LOSES_CHARGE, addresses[i], 0, 1 << 30, value);
            CHECK(runTest(0) == false && result.errors == 0);
            // The random data is also inverted, so one of the two times the bit had the other value
            CHECK(runTest(HOLD_MS) == false && result.errors == 1);
            checkFound(addresses[i], addresses[i]);
        }
    }
}

static void testSkippedChips(void) {
    startTest("RAM test: chips that are skipped");
    for (uint32_t chips = 0; chips <= RAMTEST_ALL_CHIPS; chips++) {
        setFault(STUCK, 128 * MB + 0x20, 0, 1, 1); // Chip 3
        testedChips = chips;
        CHECK(runTest(0) == false);
        CHECK(wrongAccessCount == 0);
        CHECK((result.errors != 0) == ((chips & 4) != 0));
        CHECK(result.chipErrors[2][2] == result.errors);
        CHECK(progressCount == CHUNK_COUNT * SWEEP_COUNT);
    }
}

static void testStop(void) {
    startTest("RAM test: stop");
    for (uint32_t i = 1; i <= CHUNK_COUNT * SWEEP_COUNT; i++) {
        reset();
        stopAtProgress = i;
        CHECK(runTest(HOLD_MS));
        CHECK(progressCount == i && accessCount == accessesAtStop);
    }
    for (uint32_t i = 1; i <= 2; i++) {
        reset();
        stopAtHold = i;
        CHECK(runTest(HOLD_MS));
        CHECK(holdCount == i && accessCount == accessesAtStop);
    }
}

static void testErrorLog(void) {
    startTest("RAM test: list of errors");
    reset();
    for (uint32_t i = 0; i < RAMTEST_LOG_SIZE + 4; i++) {
        recordFault(&result, i * 4, i, i + 1);
        recordFault(&result, i * 4, 100, 101); // Same address, not listed again
    }
    CHECK(result.errors == 2 * (RAMTEST_LOG_SIZE + 4) && result.faultCount == RAMTEST_LOG_SIZE);
    for (uint32_t i = 0; i < RAMTEST_LOG_SIZE; i++) {
        CHECK(result.faults[i].address == i * 4 && result.faults[i].expected == i && result.faults[i].actual == i + 1);
    }

    // The counters don't start again from 0
    result.errors           = 0xFFFFFFFE;
    result.chipErrors[3][1] = 0xFFFFFFFD;
    for (int i = 0; i < 4; i++) {
        recordFault(&result, 192 * MB + 0x10, 0, 1);
    }
    CHECK(result.errors == 0xFFFFFFFF && result.chipErrors[3][1] == 0xFFFFFFFF);

    // Another run adds to them
    setFault(STUCK, RAM_START, 0, 1, 1);
    runTest(0);
    const uint32_t errors = result.errors;
    runTest(0);
    CHECK(errors != 0 && result.errors == 2 * errors && result.faultCount == 1);
}

static void testMirroredChips(void) {
    startTest("RAM test: chips that don't answer");
    isMirrorTest     = true;
    wrongAccessCount = 0;
    for (missingChips = 0; missingChips <= RAMTEST_ALL_CHIPS; missingChips++) {
        CHECK(ramtestFindMirroredChips(MIRROR_BUFFER, 64 * MB, 128 * MB) == missingChips);
        CHECK(ramtestFindMirroredChips(MIRROR_BUFFER, 128 * MB, 256 * MB) == missingChips);
    }
    CHECK(wrongAccessCount == 0);
    isMirrorTest = false;
}

void testRamTest(void) {
    testGoodRam();
    testBadBits();
    testCoupledWords();
    testLostCharge();
    testSkippedChips();
    testStop();
    testErrorLog();
    testMirroredChips();
}
