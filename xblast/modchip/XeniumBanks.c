// SPDX-License-Identifier: GPL-2.0-or-later

#include "XeniumBanks.h"
#include "FlashLowLevel.h"
#include "UserBanks.h"
#include "lib/misc/crc32.h"
#include "md5.h"
#include "stdlib.h"
#include "string.h"

#define BLOCK_SIZE  (256 * 1024) // The smallest bank
#define BLOCK_COUNT 4

#define RECOVERY_START 0x1C0000 // In the flash chip

// Settings of PrometheOS: CRC32 of what follows, version (major, minor, patch, unused), then an entry for each
// 256KB block. What comes after the entries changes with each version. PrometheOS resets all of it if the version isn't
// its own, or if the CRC32 is wrong.
#define PROMETHEOS_OFFSET      (0x1F8000 - RECOVERY_START)
#define PROMETHEOS_SECTOR_SIZE (8 * 1024) // Nothing else is in there
#define PROMETHEOS_HEADER_SIZE 8
#define PROMETHEOS_LAST_MINOR  6 // Of the versions that were checked. The next ones could have something else in the entries.
#define PROMETHEOS_LED_GREEN   2

#define READ_TRIES   3
#define ERASE_CHECKS 10000 // Each one waits until the chip looks ready
#define WRITE_TRIES  10    // Of each byte

typedef struct {
    uint8_t firstMinor; // Of version 1.x
    uint8_t entryCount;
    uint8_t entrySize;   // The first byte is the color of the LED
    uint8_t slotsOffset; // Number of blocks the BIOS uses. 0: no BIOS starts in this block.
    uint8_t nameOffset;
} PrometheOSFormat;

// Newest first. The checksum of the versions before these can't be verified.
static const PrometheOSFormat prometheOSFormats[] = {
    {4, 16, 68, 1, 4},
    {2,  4, 44, 1, 2},
};

static uint8_t  prometheOS[PROMETHEOS_SECTOR_SIZE]; // Copy of the sector
static char     saveProblem[60];

// Size of the settings, 0 if they're not valid. It isn't saved, and depends on the version.
static uint32_t getPrometheOSSize(const PrometheOSFormat* format) {
    const uint32_t minSize = PROMETHEOS_HEADER_SIZE + format->entryCount * format->entrySize;
    uint32_t       checksum;
    uint32_t       state = 0xFFFFFFFF;

    memcpy(&checksum, prometheOS, sizeof(checksum));
    for (uint32_t i = sizeof(checksum); i < PROMETHEOS_SECTOR_SIZE; i++) {
        state = crc32update(state, prometheOS[i]);
        if (i + 1 >= minSize && ~state == checksum) {
            return i + 1;
        }
    }
    return 0;
}

// The recovery bank has to be selected. NULL if there are no valid settings.
static const PrometheOSFormat* loadPrometheOS(uint32_t* size) {
    for (uint32_t i = 0; i < PROMETHEOS_SECTOR_SIZE; i++) {
        prometheOS[i] = FlashLowLevel_ReadByte(PROMETHEOS_OFFSET + i);
    }

    for (int i = 0; i < sizeof(prometheOSFormats) / sizeof(prometheOSFormats[0]); i++) {
        if (prometheOS[4] == 1 && prometheOS[5] >= prometheOSFormats[i].firstMinor) {
            *size = getPrometheOSSize(&prometheOSFormats[i]);
            return *size != 0 ? &prometheOSFormats[i] : NULL;
        }
    }
    return NULL;
}

typedef enum {
    PrometheOSList_None,
    PrometheOSList_Unknown, // From a newer version. Only its names are used.
    PrometheOSList_Trusted
} PrometheOSList;

static PrometheOSList readPrometheOSList(void) {
    uint32_t                size;
    const PrometheOSFormat* format = loadPrometheOS(&size);
    char                    name[USER_BANK_NAME_SIZE + 1];

    if (format == NULL) {
        return PrometheOSList_None;
    }

    for (int block = 0; block < BLOCK_COUNT; block++) {
        const uint8_t* entry = &prometheOS[PROMETHEOS_HEADER_SIZE + block * format->entrySize];
        const int      bank  = UserBanks_find(block * BLOCK_SIZE, entry[format->slotsOffset] * BLOCK_SIZE);

        if (bank >= 0) {
            memcpy(name, &entry[format->nameOffset], USER_BANK_NAME_SIZE);
            name[USER_BANK_NAME_SIZE] = '\0';
            UserBanks_addToList(bank, name);
        }
    }
    return prometheOS[5] <= PROMETHEOS_LAST_MINOR ? PrometheOSList_Trusted : PrometheOSList_Unknown;
}

static bool waitForFlash(void) {
    for (uint32_t i = 0; i < 30000000; i++) { // Each one reads the flash, so this is more than the 15 seconds an erase can take
        if (FlashLowLevel_DeviceIsBusy() == false) {
            return true;
        }
    }
    return false;
}

static bool isPrometheOSErased(void) {
    for (uint32_t i = 0; i < PROMETHEOS_SECTOR_SIZE; i++) {
        if (FlashLowLevel_ReadByte(PROMETHEOS_OFFSET + i) != 0xFF) {
            return false;
        }
    }
    return true;
}

// Only this sector, not what is next to it. The chip can look ready too early, and ignores everything until it's done.
static bool erasePrometheOS(void) {
    FlashLowLevel_EraseSector(PROMETHEOS_OFFSET);
    for (int checks = 0; checks < ERASE_CHECKS; checks++) {
        if (waitForFlash() == false) {
            FlashLowLevel_Reset();
            strcpy(saveProblem, "The chip stays busy.");
            return false;
        }
        if (isPrometheOSErased()) {
            return true;
        }
    }
    strcpy(saveProblem, "Can't erase it.");
    return false;
}

static bool writePrometheOSByte(uint32_t position) {
    const uint32_t address = PROMETHEOS_OFFSET + position;
    const uint8_t  byte    = prometheOS[position];

    for (int tries = 0; tries < WRITE_TRIES && FlashLowLevel_ReadByte(address) != byte; tries++) {
        FlashLowLevel_WriteByte(address, byte);
        if (waitForFlash() == false) {
            FlashLowLevel_Reset();
            break;
        }
    }
    return FlashLowLevel_ReadByte(address) == byte;
}

static bool writePrometheOS(void) {
    if (erasePrometheOS() == false) {
        return false;
    }
    for (uint32_t i = 0; i < PROMETHEOS_SECTOR_SIZE; i++) {
        if (writePrometheOSByte(i) == false) {
            sprintf(saveProblem, "Can't write byte %u: %02X instead of %02X.", i, FlashLowLevel_ReadByte(PROMETHEOS_OFFSET + i), prometheOS[i]);
            return false;
        }
    }

    // Everything once more, in case a write has changed another byte
    for (uint32_t i = 0; i < PROMETHEOS_SECTOR_SIZE; i++) {
        if (FlashLowLevel_ReadByte(PROMETHEOS_OFFSET + i) != prometheOS[i]) {
            sprintf(saveProblem, "Byte %u has changed: %02X instead of %02X.", i, FlashLowLevel_ReadByte(PROMETHEOS_OFFSET + i), prometheOS[i]);
            return false;
        }
    }
    return true;
}

// Returns true if something is different
static bool updatePrometheOS(const PrometheOSFormat* format, uint32_t size, int bank, bool hasBIOS) {
    static uint8_t previous[PROMETHEOS_SECTOR_SIZE];
    const uint32_t first = xeniumBanks[bank].start / BLOCK_SIZE;
    const uint32_t count = xeniumBanks[bank].size / BLOCK_SIZE;
    uint32_t       state = 0xFFFFFFFF;

    memcpy(previous, prometheOS, sizeof(previous));
    for (uint32_t block = 0; block < BLOCK_COUNT; block++) {
        uint8_t*       entry = &prometheOS[PROMETHEOS_HEADER_SIZE + block * format->entrySize];
        const uint32_t slots = entry[format->slotsOffset];

        if (hasBIOS && block == first) {
            if (slots != count) { // Keep the color, and if it starts by itself, when a bank is flashed again
                memset(entry, 0, format->entrySize);
                entry[0]                   = PROMETHEOS_LED_GREEN;
                entry[format->slotsOffset] = count;
            }
            memset(&entry[format->nameOffset], 0, NEXT_NAME_SIZE + 1);
            strcpy((char*)&entry[format->nameOffset], UserBanks_getNextName());
        } else if (slots != 0 && block < first + count && first < block + slots) {
            memset(entry, 0, format->entrySize); // It was there
        }
    }

    for (uint32_t i = sizeof(state); i < size; i++) {
        state = crc32update(state, prometheOS[i]);
    }
    state = ~state;
    memcpy(prometheOS, &state, sizeof(state));
    return memcmp(previous, prometheOS, sizeof(previous)) != 0;
}

bool XeniumBanks_saveList(int bank, bool hasBIOS) {
    const PrometheOSFormat* format = NULL;
    uint32_t                size;
    bool                    isSaved = false;

    // Being able to read valid settings is also what proves that the right sector is about to be erased.
    for (int tries = 0; tries < READ_TRIES && format == NULL; tries++) {
        Xenium_selectBank(FlashBank_XeniumRecovery);
        format = loadPrometheOS(&size);
    }
    if (format == NULL || prometheOS[5] > PROMETHEOS_LAST_MINOR) {
        sprintf(saveProblem, "Can't read it: %02X %02X %02X %02X, version %u.%u.%u.", prometheOS[0], prometheOS[1], prometheOS[2], prometheOS[3], prometheOS[4], prometheOS[5], prometheOS[6]);
    } else {
        isSaved = updatePrometheOS(format, size, bank, hasBIOS) == false;
        for (int tries = 0; tries < 3 && isSaved == false; tries++) {
            isSaved = writePrometheOS();
        }
    }
    Xenium_selectBank(FlashBank_OSBank);
    return isSaved;
}

const char* XeniumBanks_getSaveProblem(void) {
    return saveProblem;
}

// Settings of XeniumOS: size of the text (32 bits), its MD5 in hexadecimal, 0, then a "Key=value" text.
// VirtualBank<n> is an entry of its menu. The user can add and remove them, whatever is in flash.
#define XENIUMOS_OFFSET      (0x1FC000 - RECOVERY_START)
#define XENIUMOS_MAX_SIZE    (16 * 1024) // The flash sector it's in
#define XENIUMOS_HEADER_SIZE 37
#define XENIUMOS_ITEM_COUNT  12
#define XENIUMOS_TYPE_FLASH  2 // The other ones are on the hard drive

typedef struct {
    int  type;
    int  bank; // Register value
    char name[USER_BANK_NAME_SIZE + 1];
} XeniumOSItem;

static uint8_t readXeniumOS(uint32_t offset) {
    return FlashLowLevel_ReadByte(XENIUMOS_OFFSET + offset);
}

// Size of the text, 0 if it's not valid
static uint32_t getXeniumOSSize(void) {
    uint32_t size = 0;
    uint8_t  hash[16], byte;
    char     hexHash[33];
    MD5_CTX  context;

    for (int i = 3; i >= 0; i--) {
        size = (size << 8) | readXeniumOS(i);
    }
    if (size == 0 || size > XENIUMOS_MAX_SIZE - XENIUMOS_HEADER_SIZE) {
        return 0;
    }

    MD5_Init(&context);
    for (uint32_t i = 0; i < size; i++) {
        byte = readXeniumOS(XENIUMOS_HEADER_SIZE + i);
        MD5_Update(&context, &byte, 1);
    }
    MD5_Final(hash, &context);

    for (int i = 0; i < 16; i++) {
        sprintf(&hexHash[i * 2], "%02x", hash[i]);
    }
    for (int i = 0; i < 32; i++) {
        if (readXeniumOS(4 + i) != hexHash[i]) {
            return 0;
        }
    }
    return size;
}

static void readXeniumOSLine(const char* line, XeniumOSItem* items) {
    const char* prefix = "VirtualBank";
    char *      field, *value;
    int32_t     index;

    if (strncmp(line, prefix, strlen(prefix)) != 0) {
        return;
    }
    index = strtol(line + strlen(prefix), &field, 10);
    value = strchr(field, '=');
    if (index < 0 || index >= XENIUMOS_ITEM_COUNT || value == NULL) {
        return;
    }
    value++;

    if (strncmp(field, ".Name=", 6) == 0) {
        strncpy(items[index].name, value, USER_BANK_NAME_SIZE);
    } else if (strncmp(field, ".Type=", 6) == 0) {
        items[index].type = atoi(value);
    } else if (strncmp(field, ".Bank=", 6) == 0) {
        items[index].bank = atoi(value);
    }
}

static void readXeniumOSList(void) {
    const uint32_t size = getXeniumOSSize();
    XeniumOSItem   items[XENIUMOS_ITEM_COUNT];
    char           line[64]; // Longer ones are cut, only the end of the name can be in there
    uint32_t       length = 0;

    memset(items, 0, sizeof(items));
    for (uint32_t i = 0; i < size; i++) {
        const char c = readXeniumOS(XENIUMOS_HEADER_SIZE + i);

        if (c == '\n') {
            line[length] = '\0';
            readXeniumOSLine(line, items);
            length = 0;
        } else if (length < sizeof(line) - 1) {
            line[length++] = c;
        }
    }

    for (int i = 0; i < XENIUMOS_ITEM_COUNT; i++) {
        for (int bank = 0; bank < XENIUM_BANK_COUNT; bank++) {
            // The other half of 4MB modchips has bigger values
            if (items[i].type == XENIUMOS_TYPE_FLASH && items[i].bank == xeniumBanks[bank].bank - XENIUM_BANK_FLAG) {
                UserBanks_addToList(bank, items[i].name);
            }
        }
    }
}

bool XeniumBanks_readList(void) {
    PrometheOSList list;

    Xenium_selectBank(FlashBank_XeniumRecovery);
    list = readPrometheOSList();
    if (list == PrometheOSList_None) { // XeniumOS has something else there. Its settings can be left from before.
        readXeniumOSList();
    }
    Xenium_selectBank(FlashBank_OSBank);
    return list == PrometheOSList_Trusted;
}
