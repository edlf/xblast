// SPDX-License-Identifier: GPL-2.0-or-later

#include "PrometheOS.h"
#include "FlashLowLevel.h"
#include "ModchipBanks.h"
#include "ModchipControl.h"
#include "Modxo.h"
#include "UserBanks.h"
#include "Xenium.h"
#include "lib/misc/crc32.h"
#include "string.h"
#include "xblast/HardwareIdentifier.h"

#define BLOCK_SIZE    (256 * 1024) // The smallest bank
#define BLOCKS_PER_MB 4

// Where the settings are, in the bank of selectBank(). Same thing in both modchips.
#define XENIUM_OFFSET      0x38000
#define XENIUM_SECTOR_SIZE (8 * 1024)
#define MODXO_OFFSET       0x3F000 // See MODXO_SECTOR_SIZE too
#define SECTOR_SIZE_MAX    XENIUM_SECTOR_SIZE

// Settings of PrometheOS: CRC32 of what follows, version (major, minor, patch, unused), then an entry for each
// 256KB block. What comes after the entries changes with each version. PrometheOS resets all of it if the version isn't
// its own, or if the CRC32 is wrong.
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

static uint8_t  prometheOS[SECTOR_SIZE_MAX]; // Copy of the sector
static char     saveProblem[60];

// The sector they are in, nothing else is in there. selectBank() makes it readable.
static uint32_t getOffset(void) {
    return isModxo() ? MODXO_OFFSET : XENIUM_OFFSET;
}

static uint32_t getSectorSize(void) {
    return isModxo() ? MODXO_SECTOR_SIZE : XENIUM_SECTOR_SIZE;
}

static void selectBank(void) {
    if (isModxo()) {
        Modxo_selectPrometheOS();
    } else {
        Xenium_selectBank(FlashBank_XeniumRecovery);
    }
}

// Size of the settings, 0 if they're not valid. It isn't saved, and depends on the version.
static uint32_t getPrometheOSSize(const PrometheOSFormat* format) {
    const uint32_t minSize = PROMETHEOS_HEADER_SIZE + format->entryCount * format->entrySize;
    uint32_t       checksum;
    uint32_t       state = 0xFFFFFFFF;

    memcpy(&checksum, prometheOS, sizeof(checksum));
    for (uint32_t i = sizeof(checksum); i < getSectorSize(); i++) {
        state = crc32update(state, prometheOS[i]);
        if (i + 1 >= minSize && ~state == checksum) {
            return i + 1;
        }
    }
    return 0;
}

// Only the groups of 7 banks. PrometheOS doesn't know the last bank of a Xenium.
static int getListedBlockCount(void) {
    return getUserBankCount() / USER_BANKS_PER_MB * BLOCKS_PER_MB;
}

// If there is an entry for each of them
static bool hasAllEntries(const PrometheOSFormat* format) {
    return format->entryCount >= getListedBlockCount();
}

// The one of the version in the copy, NULL if it's too old or not a version
static const PrometheOSFormat* findFormat(void) {
    for (int i = 0; i < sizeof(prometheOSFormats) / sizeof(prometheOSFormats[0]); i++) {
        if (prometheOS[4] == 1 && prometheOS[5] >= prometheOSFormats[i].firstMinor) {
            return &prometheOSFormats[i];
        }
    }
    return NULL;
}

static bool isNewerVersion(void) {
    return prometheOS[5] > PROMETHEOS_LAST_MINOR;
}

// Leaves the bank selected. NULL if there are no valid settings. Their size is 0 if there are none, or if they're damaged.
static const PrometheOSFormat* loadPrometheOS(uint32_t* size) {
    const PrometheOSFormat* format = NULL;

    *size                          = 0;
    for (int tries = 0; tries < READ_TRIES && *size == 0; tries++) {
        selectBank();
        for (uint32_t i = 0; i < getSectorSize(); i++) {
            prometheOS[i] = FlashLowLevel_ReadByte(getOffset() + i);
        }
        format = findFormat();
        *size  = format != NULL ? getPrometheOSSize(format) : 0;
    }
    return *size != 0 && hasAllEntries(format) ? format : NULL;
}

PrometheOSList PrometheOS_readList(void) {
    uint32_t                size;
    const PrometheOSFormat* format = loadPrometheOS(&size);
    char                    name[USER_BANK_NAME_SIZE + 1];

    switchOSBank(FlashBank_OSBank);
    if (format == NULL) {
        const bool isDamaged = size == 0 && findFormat() != NULL && isNewerVersion() == false;

        return isDamaged ? PrometheOSList_Damaged : PrometheOSList_None;
    }

    UserBanks_clearList();
    for (int block = 0; block < getListedBlockCount(); block++) {
        const uint8_t* entry = &prometheOS[PROMETHEOS_HEADER_SIZE + block * format->entrySize];
        const int      bank  = UserBanks_find(getUserBank(0)->start + block * BLOCK_SIZE, entry[format->slotsOffset] * BLOCK_SIZE);

        if (bank >= 0) {
            memcpy(name, &entry[format->nameOffset], USER_BANK_NAME_SIZE);
            name[USER_BANK_NAME_SIZE] = '\0';
            UserBanks_addToList(bank, name);
        }
    }
    return isNewerVersion() ? PrometheOSList_Unknown : PrometheOSList_Trusted;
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
    for (uint32_t i = 0; i < getSectorSize(); i++) {
        if (FlashLowLevel_ReadByte(getOffset() + i) != 0xFF) {
            return false;
        }
    }
    return true;
}

// Only this sector, not what is next to it. The chip can look ready too early, and ignores everything until it's done.
static bool erasePrometheOS(void) {
    const int maxChecks = isModxo() ? 1 : ERASE_CHECKS; // A Modxo knows when it's done

    FlashLowLevel_EraseSector(getOffset());
    for (int checks = 0; checks < maxChecks; checks++) {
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
    const uint32_t address = getOffset() + position;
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

static bool writePrometheOSBytes(void) {
    for (uint32_t i = 0; i < getSectorSize(); i++) {
        if (writePrometheOSByte(i) == false) {
            sprintf(saveProblem, "Can't write byte %u: %02X instead of %02X.", i, FlashLowLevel_ReadByte(getOffset() + i), prometheOS[i]);
            return false;
        }
    }
    return true;
}

static bool writePrometheOSSector(void) {
    FlashLowLevel_WriteSector(getOffset(), prometheOS);
    if (waitForFlash() == false) {
        strcpy(saveProblem, "The chip stays busy.");
        return false;
    }
    return true;
}

static bool writePrometheOS(void) {
    if (erasePrometheOS() == false) {
        return false;
    }
    if ((isModxo() ? writePrometheOSSector() : writePrometheOSBytes()) == false) {
        return false;
    }

    // Everything once more, in case a write has changed another byte
    for (uint32_t i = 0; i < getSectorSize(); i++) {
        if (FlashLowLevel_ReadByte(getOffset() + i) != prometheOS[i]) {
            sprintf(saveProblem, "Byte %u has changed: %02X instead of %02X.", i, FlashLowLevel_ReadByte(getOffset() + i), prometheOS[i]);
            return false;
        }
    }
    return true;
}

// Returns true if something is different
static bool updatePrometheOS(const PrometheOSFormat* format, uint32_t size, int bank, bool hasBIOS) {
    static uint8_t previous[SECTOR_SIZE_MAX];
    const uint32_t first = (getUserBank(bank)->start - getUserBank(0)->start) / BLOCK_SIZE;
    const uint32_t count = getUserBank(bank)->size / BLOCK_SIZE;
    uint32_t       state = 0xFFFFFFFF;

    memcpy(previous, prometheOS, sizeof(previous));
    for (uint32_t block = 0; block < format->entryCount; block++) {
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

bool PrometheOS_saveList(int bank, bool hasBIOS) {
    uint32_t                size;
    // Being able to read valid settings is also what proves that the right sector is about to be erased.
    const PrometheOSFormat* format  = loadPrometheOS(&size);
    bool                    isSaved = false;

    if (format == NULL || isNewerVersion()) {
        sprintf(saveProblem, "Can't read it: %02X %02X %02X %02X, version %u.%u.%u.", prometheOS[0], prometheOS[1], prometheOS[2], prometheOS[3], prometheOS[4], prometheOS[5], prometheOS[6]);
    } else {
        isSaved = updatePrometheOS(format, size, bank, hasBIOS) == false;
        // A Modxo can't be reset, so there is no other try if it's stuck
        for (int tries = 0; tries < 3 && isSaved == false && Modxo_isBusy() == false; tries++) {
            isSaved = writePrometheOS();
        }
    }
    switchOSBank(FlashBank_OSBank);
    return isSaved;
}

const char* PrometheOS_getSaveProblem(void) {
    return saveProblem;
}
