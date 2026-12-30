// SPDX-License-Identifier: GPL-2.0-or-later

#include "cpu.h"
#include "memory_layout.h"
#include "string.h"
#include "tests.h"
#include <stdlib.h>

#define KB 1024
#define MB (1024 * KB)

#define HEAP_SIZE (22 * MB)

static uint8_t  heap[HEAP_SIZE] __attribute__((aligned(16 * KB)));
static uint32_t disabledCount; // Of disableInterrupts()

static uint32_t fakeDisableInterrupts(void) {
    disabledCount++;
    return 0x246;
}

static void fakeRestoreInterrupts(uint32_t flags) {
    CHECK(flags == 0x246);
    disabledCount--;
}

#undef MEMORYMANAGERSTART
#define MEMORYMANAGERSTART ((uint32_t)heap)
#define disableInterrupts  fakeDisableInterrupts
#define restoreInterrupts  fakeRestoreInterrupts
#define malloc             heapMalloc
#define calloc             heapCalloc
#define free               heapFree
#include "lib/misc/Heap.c"
#undef malloc
#undef calloc
#undef free

static bool isFilled(const uint8_t* data, uint8_t value, uint32_t size) {
    for (uint32_t i = 0; i < size; i++) {
        if (data[i] != value) {
            return false;
        }
    }
    return true;
}

static void testSizes(void) {
    uint8_t* first;
    uint8_t* second;

    startTest("Heap: sizes");
    memset(heap, 0xA5, sizeof(heap));
    initHeap();

    first  = heapMalloc(1);
    second = heapMalloc(16 * KB);
    CHECK(first == heap && second == heap + 16 * KB);
    CHECK(heapMalloc(16 * KB + 1) == heap + 32 * KB);
    CHECK(heapMalloc(0) == heap + 64 * KB);

    // The first place that's large enough
    heapFree(second);
    CHECK(heapMalloc(17 * KB) == heap + 80 * KB);
    CHECK(heapMalloc(100) == second);

    CHECK(heapMalloc(5 * MB) != NULL && heapMalloc(5 * MB + 1) == NULL && heapMalloc(0xFFFFFFFF) == NULL);
    CHECK(heapCalloc(0x10000, 0x10001) == NULL && heapCalloc(0x80000000, 2) == NULL);

    initHeap();
    first = heapCalloc(1000, 20);
    CHECK(isFilled(first, 0, 20000) && first[20000] == 0xA5);
    CHECK(heapCalloc(0, 20) != NULL && heapCalloc(20, 0) != NULL);
}

static void testFree(void) {
    uint8_t* first;
    uint8_t* second;

    startTest("Heap: what wasn't allocated can't be freed");
    initHeap();
    first  = heapMalloc(100 * KB);
    second = heapMalloc(100 * KB);
    heapFree(NULL);
    heapFree(first + 1);
    heapFree(first + 16 * KB);
    heapFree((void*)(MEMORYMANAGERSTART - 16 * KB));
    heapFree((void*)(MEMORYMANAGERSTART + HEAP_SIZE));
    CHECK(heapMalloc(1) == second + 112 * KB);

    heapFree(first);
    heapFree(first);
    CHECK(heapMalloc(112 * KB) == first);
    CHECK(heapMalloc(1) == second + 128 * KB);
}

static void testFull(void) {
    uint32_t count = 0;

    startTest("Heap: all of it can be used");
    initHeap();
    while (heapMalloc(1) != NULL) {
        count++;
    }
    CHECK(count == HEAP_SIZE / (16 * KB));
    heapFree(heap + HEAP_SIZE - 16 * KB);
    CHECK(heapMalloc(16 * KB + 1) == NULL);
    CHECK(heapMalloc(16 * KB) == heap + HEAP_SIZE - 16 * KB);

    initHeap();
    for (count = 0; count < 4; count++) {
        CHECK(heapMalloc(5 * MB) == heap + count * 5 * MB);
    }
    CHECK(heapMalloc(5 * MB) == NULL && heapMalloc(2 * MB) == heap + 20 * MB && heapMalloc(1) == NULL);
}

// Nothing changes what is in the others
static void testRandom(void) {
    static struct {
        uint8_t* data;
        uint32_t size;
    } used[200];
    uint32_t random = 1;
    bool     isKept = true;

    startTest("Heap: many at the same time");
    initHeap();
    memset(used, 0, sizeof(used));
    for (int step = 0; step < 20000; step++) {
        random            = random * 1103515245 + 12345;
        const uint32_t i  = (random >> 8) % 200;
        const uint32_t kb = (random >> 20) % 8 == 0 ? 500 : 40;

        if (used[i].data != NULL) {
            isKept = isKept && isFilled(used[i].data, i, used[i].size);
            heapFree(used[i].data);
            used[i].data = NULL;
        } else {
            used[i].size = (random >> 4) % (kb * KB) + 1;
            used[i].data = heapMalloc(used[i].size);
            if (used[i].data != NULL) {
                memset(used[i].data, i, used[i].size);
            }
        }
    }
    CHECK(isKept);
    for (int i = 0; i < 200; i++) {
        heapFree(used[i].data);
    }
    CHECK(isFilled(clusters, CLUSTER_FREE, sizeof(clusters)));
    CHECK(disabledCount == 0);
}

void testHeap(void) {
    testSizes();
    testFree();
    testFull();
    testRandom();
}
