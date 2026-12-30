// SPDX-License-Identifier: GPL-2.0-or-later

// malloc() and free(). The heap is divided in clusters of 16KB, and nothing shares a cluster. That wastes some RAM,
// but there is enough of it, and everything is aligned well enough for the USB controller.

#include "Heap.h"
#include "cpu.h"
#include "memory_layout.h"
#include "stdlib.h"
#include "string.h"
#include <stdbool.h>
#include <stdint.h>

#define CLUSTER_SIZE  (16 * 1024)
#define CLUSTER_COUNT (MEMORYMANAGERSIZE / CLUSTER_SIZE)

#define MAX_SIZE (5 * 1024 * 1024)

enum {
    CLUSTER_FREE,
    CLUSTER_FIRST, // Of something that was allocated
    CLUSTER_NEXT   // Belongs to the one before
};

static uint8_t clusters[CLUSTER_COUNT];

void           initHeap(void) {
    memset(clusters, CLUSTER_FREE, sizeof(clusters));
}

// The first place with enough free clusters. Returns false if there is none.
static bool findFree(uint32_t count, uint32_t* first) {
    uint32_t found = 0;

    for (uint32_t i = 0; i < CLUSTER_COUNT; i++) {
        if (clusters[i] != CLUSTER_FREE) {
            found = 0;
            continue;
        }
        found++;
        if (found == count) {
            *first = i + 1 - count;
            return true;
        }
    }
    return false;
}

void* malloc(size_t size) {
    const uint32_t count = size == 0 ? 1 : (size + CLUSTER_SIZE - 1) / CLUSTER_SIZE;
    uint32_t       flags, first;
    void*          result = NULL;

    if (size > MAX_SIZE) {
        return NULL;
    }

    flags = disableInterrupts(); // Interrupt handlers allocate memory too
    if (findFree(count, &first)) {
        clusters[first] = CLUSTER_FIRST;
        memset(&clusters[first + 1], CLUSTER_NEXT, count - 1);
        result = (void*)(MEMORYMANAGERSTART + first * CLUSTER_SIZE);
    }
    restoreInterrupts(flags);
    return result;
}

void* calloc(size_t count, size_t size) {
    void* result;

    if (size != 0 && count > MAX_SIZE / size) {
        return NULL;
    }

    result = malloc(count * size);
    if (result != NULL) {
        memset(result, 0, count * size);
    }
    return result;
}

void free(void* pointer) {
    const uint32_t offset = (uint32_t)pointer - MEMORYMANAGERSTART;
    uint32_t       i      = offset / CLUSTER_SIZE;
    uint32_t       flags;

    // NULL, or not from malloc()
    if (i >= CLUSTER_COUNT || offset % CLUSTER_SIZE != 0) {
        return;
    }

    flags = disableInterrupts();
    if (clusters[i] == CLUSTER_FIRST) { // It isn't if this was already freed
        clusters[i] = CLUSTER_FREE;
        for (i++; i < CLUSTER_COUNT && clusters[i] == CLUSTER_NEXT; i++) {
            clusters[i] = CLUSTER_FREE;
        }
    }
    restoreInterrupts(flags);
}
