/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************
 */
// 20040924 - Updated by dmp to include more str functions, and use ASM
// where possible. ASM shamelessly stolen from linux-2.6.8.1
// include/asm-i386/string.h
#include "BootLibrary.h"
#include "stdlib.h"
#include "string.h"

inline void            BootPciInterruptEnable() { __asm__ __volatile__("sti"); }

// Interrupt handlers allocate memory too. Don't enable interrupts for a caller
// that had them disabled.
static inline uint32_t disableInterrupts(void) {
    uint32_t flags;
    __asm__ __volatile__("pushfl; popl %0; cli" : "=rm"(flags) : : "memory");
    return flags;
}

static inline void restoreInterrupts(uint32_t flags) {
    __asm__ __volatile__("pushl %0; popfl" : : "rm"(flags) : "memory", "cc");
}

#define MEMORY_CLUSTER_COUNT 0x400
#define MEMORY_BLOCK_MAGIC   0x1234567


int tolower(int ch) {
    if ((uint32_t)(ch - 'A') < 26u) {
        ch += 'a' - 'A';
    }
    return ch;
}

/* -------------------------------------------------------------------- */


static uint32_t MemoryManagerStartAddress = 0;

void            MemoryManagementInitialization(void* pvStartAddress, uint32_t dwTotalMemoryAllocLength) {
    uint8_t* mem              = pvStartAddress;

    MemoryManagerStartAddress = (uint32_t)pvStartAddress;

    // Prepare the memory cluster Table to be free
    memset(mem, 0x0, 0x4000);
    // Set the first cluster to be "reserved"
    mem[0] = 0xff;

    return;
}


static void* t_malloc(size_t size) {
    uint8_t* memsmall = (void*)MemoryManagerStartAddress;
    uint32_t counter;
    uint32_t dummy      = 0;
    uint32_t blockcount = 0;
    uint32_t temp;

    // this is for 16 kbyes allocations (quick & fast)
    if (size < (0x4000 + 1)) {
        for (counter = 1; counter < 0x400; counter++) {
            if (memsmall[counter] == 0) {
                memsmall[counter] = 0xAA;
                return (void*)(MemoryManagerStartAddress + counter * 0x4000);
            }
        }
        // No free Memory found
        return 0;
    }

    // this is for 64 kbyte allocations (also quick)
    if (size < (0x10000 + 1)) {
        for (counter = 1; counter <= MEMORY_CLUSTER_COUNT - 4; counter++) {
            if (memcmp(&memsmall[counter], &dummy, 4) == 0) {
                dummy = 0xB8BADCFE;
                memcpy(&memsmall[counter], &dummy, 4);
                return (void*)(MemoryManagerStartAddress + counter * 0x4000);
            }
        }
        // No free Memory found
        return 0;
    }

    if (size < (5 * 1024 * 1024 + 1)) {

        uint32_t needsectory;

        temp        = (size & 0xffffc000) + 0x4000;
        needsectory = temp / 0x4000;

        for (counter = 1; counter + needsectory <= MEMORY_CLUSTER_COUNT; counter++) {
            uint32_t foundstart;

            foundstart = 1;
            for (blockcount = 0; blockcount < needsectory; blockcount++) {
                if (memsmall[counter + blockcount] != 0) {
                    foundstart = 0;
                    break;
                }
            }

            if (foundstart == 1) {
                // We found a free sector
                memset(&memsmall[counter], 0xFF, needsectory);
                memsmall[counter]                   = 0xBB;
                memsmall[counter + 1]               = 0xCC;
                memsmall[counter + needsectory - 2] = 0xCC;
                memsmall[counter + needsectory - 1] = 0xBB;

                return (void*)(MemoryManagerStartAddress + counter * 0x4000);
            }
        }
        return 0;
    }

    return 0;
}


static void t_free(void* ptr) {
    uint8_t* memsmall = (void*)MemoryManagerStartAddress;
    uint32_t temp;
    uint32_t dummy = 0;
    uint32_t point = (uint32_t)ptr;

    // this is the offset of the Free thing
    temp           = point - MemoryManagerStartAddress;

    if ((temp & 0xffffc000) == temp) {
        // Allignement OK
        temp = temp / 0x4000;

        if (memsmall[temp] == 0xAA) {
            // Found Small Block, free it
            ptr            = NULL;
            memsmall[temp] = 0x0;
            return;
        }

        dummy = 0xB8BADCFE;
        if (memcmp(&memsmall[temp], &dummy, 4) == 0) {
            // Found 64 K block, free it
            ptr   = NULL;
            dummy = 0;
            memset(&memsmall[temp], dummy, 4);
            return;
        }


        // Only 3 bytes, the 4th one is already the end marker for 5 cluster blocks
        dummy = 0xFFFFCCBB;
        if (memcmp(&memsmall[temp], &dummy, 3) == 0) {
            uint32_t counter;
            // Found 64 K block, free it
            ptr = NULL;
            for (counter = temp; counter < MEMORY_CLUSTER_COUNT - 1; counter++) {
                if ((memsmall[counter] == 0xCC) && (memsmall[counter + 1] == 0xBB)) {
                    // End detected
                    memsmall[counter]     = 0;
                    memsmall[counter + 1] = 0;
                    return;
                }
                memsmall[counter] = 0;
            }
            return;
        }
    }
}


void* malloc(size_t size) {

    size_t    temp;
    uint8_t*  tempmalloc;
    uint32_t* tempmalloc1;
    uint32_t* tempmalloc2;
    uint32_t  flags;

    temp = (size + 0x200) & 0xffFFff00;
    if (temp < size) {
        return NULL;
    }

    flags      = disableInterrupts();
    tempmalloc = t_malloc(temp);
    if (tempmalloc == NULL) {
        restoreInterrupts(flags);
        return NULL;
    }
    tempmalloc2 = (uint32_t*)tempmalloc;

    tempmalloc  = (uint8_t*)((uint32_t)(tempmalloc + 0x100) & 0xffFFff00);
    tempmalloc1 = (uint32_t*)tempmalloc;
    tempmalloc1--;
    tempmalloc1--;
    tempmalloc1[0] = (uint32_t)tempmalloc2;
    tempmalloc1[1] = MEMORY_BLOCK_MAGIC;
    restoreInterrupts(flags);

    return tempmalloc;
}

void* calloc(size_t __nmemb, size_t __size) {
    void* ptr;

    if (__size && __nmemb > (size_t)-1 / __size) {
        return NULL;
    }

    ptr = malloc(__nmemb * __size);
    if (ptr) {
        memset(ptr, 0x00, __nmemb * __size);
    }

    return ptr;
}

void free(void* ptr) {

    uint32_t* tempmalloc1;
    uint32_t  flags;

    if (ptr == NULL) {
        return;
    }

    flags       = disableInterrupts();
    tempmalloc1 = ptr;
    tempmalloc1 -= 2;
    if (tempmalloc1[1] == MEMORY_BLOCK_MAGIC) {
        tempmalloc1[1] = 0; // Freeing it twice must not free the next owner's block
        t_free((void*)tempmalloc1[0]);
    }
    restoreInterrupts(flags);
}
