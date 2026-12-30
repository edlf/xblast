// SPDX-License-Identifier: GPL-2.0-or-later

#include "BootIde.h"
#include "damage.h"
#include "lib/time/timeManagement.h"
#include "string.h"
#include "tests.h"
#include <stdlib.h>

static int  readFakeSector(int driveId, void* buffer, uint64_t sector, int offset, int size);
static void skipTime(uint32_t ms) {
}

// The makefile hides everything defined here from the other tests
#define BootIdeReadSector readFakeSector
#define wait_ms           skipTime
#include "fs/cdrom/iso9660.c"

#define ROOT_SECTOR   20
#define FOLDER_SECTOR 21
#define FILE_SECTOR   22
#define FILE_SIZE     3000
#define SECTOR_COUNT  26

static uint8_t disc[SECTOR_COUNT][ISO_BLOCKSIZE];

static int     readFakeSector(int driveId, void* buffer, uint64_t sector, int offset, int size) {
    CHECK(driveId == 1 && offset == 0 && size == ISO_BLOCKSIZE);
    if (sector >= SECTOR_COUNT) {
        return 1;
    }
    memcpy(buffer, disc[sector], ISO_BLOCKSIZE);
    return 0;
}

// Returns its size
static uint32_t addRecord(uint8_t* record, const char* name, uint32_t nameLength, uint32_t sector, uint32_t size, bool isDirectory) {
    const uint32_t length = ISO_RECORD_HEADER_SIZE + nameLength + (nameLength % 2 == 0);

    memset(record, 0, length);
    record[0] = length;
    memcpy(&record[2], &sector, sizeof(sector));
    memcpy(&record[10], &size, sizeof(size));
    record[25] = isDirectory ? IS_DIR : 0;
    record[32] = nameLength;
    memcpy(&record[33], name, nameLength);
    return length;
}

static void addDescriptor(uint32_t sector, uint8_t type) {
    uint8_t* descriptor = disc[sector];

    descriptor[0]       = type;
    memcpy(&descriptor[1], ISO_STANDARD_ID, 5);
    memcpy(&descriptor[88], "%/E", 3);
    addRecord(&descriptor[156], "\0", 1, ROOT_SECTOR, ISO_BLOCKSIZE, true);
}

static void createDisc(bool isJoliet) {
    uint8_t* const root   = disc[ROOT_SECTOR];
    uint32_t       offset = 0;

    memset(disc, 0, sizeof(disc));
    addDescriptor(16, ISO_VD_PRIMARY);
    if (isJoliet) {
        addDescriptor(17, ISO_VD_SUPPLEMENTARY);
    }
    addDescriptor(isJoliet ? 18 : 17, ISO_VD_END);

    offset += addRecord(&root[offset], "\0", 1, ROOT_SECTOR, ISO_BLOCKSIZE, true);
    offset += addRecord(&root[offset], "\1", 1, ROOT_SECTOR, ISO_BLOCKSIZE, true);
    if (isJoliet) {
        offset += addRecord(&root[offset], "\0b\0i\0o\0s\0.\0b\0i\0n\0;\0001", 20, FILE_SECTOR, FILE_SIZE, false);
        addRecord(&root[offset], "\0f\0o\0l\0d\0e\0r", 12, FOLDER_SECTOR, ISO_BLOCKSIZE, true);
    } else {
        offset += addRecord(&root[offset], "BIOS.BIN;1", 10, FILE_SECTOR, FILE_SIZE, false);
        addRecord(&root[offset], "FOLDER", 6, FOLDER_SECTOR, ISO_BLOCKSIZE, true);
    }
    addRecord(disc[FOLDER_SECTOR], "README.;1", 9, FILE_SECTOR, 5, false);
    for (int i = 0; i < FILE_SIZE; i++) {
        disc[FILE_SECTOR + i / ISO_BLOCKSIZE][i % ISO_BLOCKSIZE] = i * 7;
    }
}

static void testDiscs(void) {
    static ISODisc opened;
    static uint8_t data[FILE_SIZE];
    DirEntry       entries[3];

    startTest("ISO: discs with and without long names");
    for (int i = 0; i < 2; i++) {
        createDisc(i == 1);
        CHECK(ISOOpenDisc(1, &opened) && opened.joliet == (i == 1) && ISOIsSameDisc(&opened));
        CHECK(ISOReadDir(&opened, &opened.root, entries, 3) == 2);
        CHECK(strcmp(entries[0].name, i == 1 ? "bios.bin" : "BIOS.BIN") == 0 && entries[0].isDirectory == false && entries[0].size == FILE_SIZE);
        CHECK(strcmp(entries[1].name, i == 1 ? "folder" : "FOLDER") == 0 && entries[1].isDirectory);
        CHECK(ISOReadFile(&opened, &entries[0], data) && memcmp(data, &disc[FILE_SECTOR], FILE_SIZE) == 0);
        CHECK(ISOReadDir(&opened, &opened.root, entries, 1) == 1);
    }
    createDisc(false);
    CHECK(ISOOpenDisc(1, &opened) && ISOReadDir(&opened, &opened.root, entries, 3) == 2);
    CHECK(ISOReadDir(&opened, &entries[1], entries, 3) == 1 && strcmp(entries[0].name, "README") == 0);
    disc[16][100] ^= 1;
    CHECK(ISOIsSameDisc(&opened) == false);
}

static void testDamagedDiscs(void) {
    static ISODisc opened;
    static uint8_t data[2 * ISO_BLOCKSIZE];

    startTest("ISO: damaged discs");
    for (int i = 0; i < 5000; i++) {
        DirEntry* const entries = malloc(8 * sizeof(DirEntry)); // To notice when it writes past the end
        int             count;

        startRandom(i);
        createDisc(i % 2);
        for (int left = 1 + pickRandom(8); left > 0; left--) {
            disc[pickRandom(3) == 0 ? 16 + pickRandom(3) : ROOT_SECTOR + pickRandom(2)][pickRandom(200)] = pickRandom(256);
        }
        if (ISOOpenDisc(1, &opened)) {
            count = ISOReadDir(&opened, &opened.root, entries, 8);
            CHECK(count >= -1 && count <= 8);
            for (int j = 0; j < count; j++) {
                CHECK(strlen(entries[j].name) <= DIRENTRY_NAME_MAX);
                if (entries[j].isDirectory == false && entries[j].size <= sizeof(data)) {
                    ISOReadFile(&opened, &entries[j], data);
                }
            }
        }
        free(entries);
    }
}

void testIso(void) {
    testDiscs();
    testDamagedDiscs();
}
