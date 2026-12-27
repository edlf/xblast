/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

// RAM test engine. Built twice: into XBlast OS for the upper RAM tests and into the standalone tester,
// which moves itself around to reach the RAM XBlast OS runs from.

#ifndef _RAMTESTENGINE_H_
#define _RAMTESTENGINE_H_

#include <stdbool.h>
#include <stdint.h>

#define RAMTEST_CHIPS        4 // The 128 bit bus is made of four 32 bit chips
#define RAMTEST_SEGMENTS     4 // Errors are counted separately for each 64MB
#define RAMTEST_SEGMENT_SIZE (64 * 1024 * 1024)
#define RAMTEST_ALL_CHIPS    0xF
#define RAMTEST_LOG_SIZE     8  // Failures kept with full details
#define RAMTEST_STEPS        10 // Six March C- data backgrounds, then random data written, checked, and both again inverted

// Keep the standalone tester position independent. Without this, calls and data can go through absolute addresses.
#pragma GCC visibility push(hidden)

typedef struct {
    uint32_t start;
    uint32_t end; // First address after the range
} RamRange;

typedef struct {
    uint32_t address;
    uint32_t expected;
    uint32_t actual;
} RamFault;

typedef struct {
    uint32_t errors;
    uint32_t chipErrors[RAMTEST_SEGMENTS][RAMTEST_CHIPS];
    uint32_t faultCount; // Used entries in faults
    RamFault faults[RAMTEST_LOG_SIZE];
} RamTestResult;

// Destroys the content of all ranges. The ranges are tested as one block, so address faults between them are found too.
// chips has a bit set for each chip to test, the words of the others are not accessed at all.
// Results are added to what is already in result. holdMs is how long random data has to survive without being accessed.
// Returns true if ramtestProgress or ramtestHold asked to stop.
bool     ramtestRun(const RamRange *ranges, uint32_t rangeCount, uint32_t chips, uint32_t holdMs, RamTestResult *result);

// Finds chips that do not answer between startOffset and endOffset, so that the RAM at the bottom answers instead.
// Checks if buffer changes when writing to the same place at each 64MB in between, nothing else can be overwritten.
// buffer has to be 64 bytes and aligned to that. Returns a bit for each chip.
uint32_t ramtestFindMirroredChips(uint32_t buffer, uint32_t startOffset, uint32_t endOffset);

// Provided by whoever uses the engine. Both return true to stop the test.
bool     ramtestProgress(uint32_t step, uint32_t done, uint32_t total, const RamTestResult *result);
bool     ramtestHold(uint32_t ms);

#pragma GCC visibility pop

#endif // _RAMTESTENGINE_H_
