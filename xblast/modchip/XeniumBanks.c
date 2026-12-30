// SPDX-License-Identifier: GPL-2.0-or-later

#include "XeniumBanks.h"
#include "FlashDriver.h"
#include "FlashLowLevel.h"
#include "lib/misc/crc32.h"
#include "md5.h"
#include "stdlib.h"
#include "string.h"
#ifdef DEV_FEATURES
#include "BootLPCMod.h"
#include "lib/misc/print.h"
#include "xblast/HardwareIdentifier.h"
#endif

#define BLOCK_SIZE  (256 * 1024) // The smallest bank
#define BLOCK_COUNT 4

#define RECOVERY_START 0x1C0000 // In the flash chip
#define NAME_SIZE      20       // As the bank names of the other modchips

static struct {
    bool isListed; // By PrometheOS or XeniumOS, or flashed since startup
    char name[NAME_SIZE + 1];
} banks[XENIUM_BANK_COUNT]; // Same order as xeniumBanks

static struct {
    bool isEmpty;
    bool isStart; // Of a BIOS
} blocks[BLOCK_COUNT];

static bool isSameBlock[BLOCK_COUNT][BLOCK_COUNT]; // Only the ones that can be mirrored
static bool isScanned;

#ifdef DEV_FEATURES
// What the last check read, to compare with what is read later
static uint8_t scanRegister;
static uint8_t scanStart[BLOCK_COUNT * 4]; // First bytes of each block
#endif

static int findBank(uint32_t start, uint32_t size) {
    for (int i = 0; i < XENIUM_BANK_COUNT; i++) {
        if (xeniumBanks[i].start == start && xeniumBanks[i].size == size) {
            return i;
        }
    }
    return -1;
}

static void addToList(int bank, const char* name) {
    if (banks[bank].isListed) {
        return;
    }
    banks[bank].isListed = true;
    for (int i = 0; i < NAME_SIZE && name[i] != '\0'; i++) {
        banks[bank].name[i] = (name[i] >= ' ' && name[i] <= '~') ? name[i] : '?';
    }
}

// Settings of PrometheOS: CRC32 of what follows, version (major, minor, patch, unused), then an entry for each
// 256KB block. What comes after the entries changes with each version. PrometheOS resets all of it if the version isn't
// its own, or if the CRC32 is wrong.
#define PROMETHEOS_OFFSET      (0x1F8000 - RECOVERY_START)
#define PROMETHEOS_SECTOR_SIZE (8 * 1024) // Nothing else is in there
#define PROMETHEOS_HEADER_SIZE 8
#define PROMETHEOS_LAST_MINOR  6  // Of the versions that were checked. The next ones could have something else in the entries.
#define PROMETHEOS_NAME_SIZE   39 // The longest that it saves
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
static bool     isPrometheOSUsed;                   // Its list is trusted, and updated
static bool     isSaveFailed;
static char     saveProblem[60];
static char     nextName[PROMETHEOS_NAME_SIZE + 1];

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

static bool readPrometheOSList(void) {
    uint32_t                size;
    const PrometheOSFormat* format = loadPrometheOS(&size);
    char                    name[NAME_SIZE + 1];

    if (format == NULL) {
        return false;
    }

    for (int block = 0; block < BLOCK_COUNT; block++) {
        const uint8_t* entry = &prometheOS[PROMETHEOS_HEADER_SIZE + block * format->entrySize];
        const int      bank  = findBank(block * BLOCK_SIZE, entry[format->slotsOffset] * BLOCK_SIZE);

        if (bank >= 0) {
            memcpy(name, &entry[format->nameOffset], NAME_SIZE);
            name[NAME_SIZE] = '\0';
            addToList(bank, name);
        }
    }
    isPrometheOSUsed = prometheOS[5] <= PROMETHEOS_LAST_MINOR;
    return true;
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
            memset(&entry[format->nameOffset], 0, PROMETHEOS_NAME_SIZE + 1);
            strcpy((char*)&entry[format->nameOffset], nextName);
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

static bool savePrometheOSList(int bank, bool hasBIOS) {
    const PrometheOSFormat* format = NULL;
    uint32_t                size;
    bool                    isSaved = false;

    // Being able to read valid settings is also what proves that the right sector is about to be erased.
    for (int tries = 0; tries < READ_TRIES && format == NULL; tries++) {
        Xenium_selectRecoveryBank();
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
    Xenium_leaveRecoveryBank();
    return isSaved;
}

void XeniumBanks_setNextName(const char* fileName) {
    uint32_t length = 0;

    if (fileName == NULL || fileName[0] == '\0') {
        fileName = "BIOS";
    }
    for (uint32_t i = 1; fileName[i] != '\0'; i++) {
        if (fileName[i] == '.') {
            length = i;
        }
    }
    if (length == 0) {
        length = strlen(fileName);
    }
    if (length > PROMETHEOS_NAME_SIZE) {
        length = PROMETHEOS_NAME_SIZE;
    }

    for (uint32_t i = 0; i < length; i++) {
        const char c = fileName[i];

        // Its web page doesn't expect quotes and backslashes
        nextName[i]  = (c >= ' ' && c <= '~' && c != '"' && c != '\\') ? c : '_';
    }
    nextName[length] = '\0';
}

bool XeniumBanks_isSaveFailed(void) {
    return isSaveFailed;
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
    char name[NAME_SIZE + 1];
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
        strncpy(items[index].name, value, NAME_SIZE);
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
                addToList(bank, items[i].name);
            }
        }
    }
}

// The 1MB bank has to be selected for the functions below
static uint8_t readBlock(int block, uint32_t offset) {
    return FlashLowLevel_ReadByte(block * BLOCK_SIZE + offset);
}

// The console needs both ends of a BIOS to start. A bigger one can have only one of them in each block.
static bool areBlockEndsEmpty(int block) {
    for (uint32_t i = 0; i < BLOCK_SIZE; i++) {
        if (i == 256) {
            i = BLOCK_SIZE - 1024;
        }
        if (readBlock(block, i) != 0xFF) {
            return false;
        }
    }
    return true;
}

static bool isBlockEmpty(int block) {
    for (uint32_t i = 0; i < BLOCK_SIZE; i += (i < 256 || i >= BLOCK_SIZE - 1024) ? 1 : 64) {
        if (readBlock(block, i) != 0xFF) {
            return false;
        }
    }
    return true;
}

static bool isBIOSStart(int block) {
    // Values the MCPX reads at power up. The first one is 0xFF00000x, x changes with the modchip.
    if (readBlock(block, 1) == 0x00 && readBlock(block, 2) == 0x00 && readBlock(block, 3) == 0xFF &&
        readBlock(block, 5) == 0x00 && readBlock(block, 6) == 0x00 && readBlock(block, 7) == 0xFF) {
        return true;
    }

    // Then it runs X-codes, always from 0x80. 1 byte for the opcode, and two 32 bit values.
    for (int i = 0; i < 4; i++) {
        const uint8_t opcode = readBlock(block, 0x80 + i * 9);

        if ((opcode < 0x02 || opcode > 0x09) && (opcode < 0x10 || opcode > 0x12) && opcode != 0xEE) {
            return false;
        }
    }
    return true;
}

static bool compareBlocks(int first, int second) {
    if (blocks[first].isEmpty || blocks[second].isEmpty) {
        return false;
    }
    for (uint32_t i = 0; i < BLOCK_SIZE; i++) {
        if (readBlock(first, i) != readBlock(second, i)) {
            return false;
        }
    }
    return true;
}

static bool isInside(int bank, int biggerBank) {
    return xeniumBanks[bank].start >= xeniumBanks[biggerBank].start &&
           xeniumBanks[bank].start + xeniumBanks[bank].size <= xeniumBanks[biggerBank].start + xeniumBanks[biggerBank].size;
}

// Nothing else starts in the middle, and the end of the BIOS is there. That's where the console starts from.
static bool isSingleBIOS(int bank) {
    const int first = xeniumBanks[bank].start / BLOCK_SIZE;
    const int last  = first + xeniumBanks[bank].size / BLOCK_SIZE - 1;

    for (int i = first + 1; i <= last; i++) {
        if (blocks[i].isStart) {
            return false;
        }
    }
    return blocks[first].isEmpty == false && blocks[last].isEmpty == false;
}

// A smaller BIOS, repeated to fill the bank
static bool isMirrored(int bank) {
    const int first = xeniumBanks[bank].start / BLOCK_SIZE;

    switch (xeniumBanks[bank].size / BLOCK_SIZE) {
    case 2:
        return isSameBlock[first][first + 1];
    case 4:
        return isSameBlock[0][2] && isSameBlock[1][3] && (isSameBlock[0][1] || isSingleBIOS(findBank(0, 2 * BLOCK_SIZE)));
    default:
        return false;
    }
}

// Seems to be the rest of a BIOS that starts in another block
static bool isContinuation(int block) {
    if (block == 0 || blocks[block].isStart || blocks[block - 1].isEmpty) {
        return false;
    }
    return block % 2 == 1 || isSingleBIOS(findBank(0, 4 * BLOCK_SIZE));
}

// Reads the whole MB several times
static void checkBlocks(void) {
    Xenium_selectBank(FlashBank_Xenium1MBBank);
    for (int i = 0; i < BLOCK_COUNT; i++) {
        blocks[i].isEmpty = isBlockEmpty(i);
        blocks[i].isStart = blocks[i].isEmpty == false && isBIOSStart(i);
    }
    isSameBlock[0][1] = compareBlocks(0, 1);
    isSameBlock[2][3] = compareBlocks(2, 3);
    isSameBlock[0][2] = compareBlocks(0, 2);
    isSameBlock[1][3] = compareBlocks(1, 3);
    Xenium_selectBank(FlashBank_OSBank);

    // The lists don't know what was flashed by something else.
    for (int i = 0; i < XENIUM_BANK_COUNT; i++) {
        if (isSingleBIOS(i) == false && isMirrored(i) == false) {
            banks[i].isListed = false;
        }
    }
}

void XeniumBanks_scan(void) {
    if (Flash_getProgress().currentFlashOp != FlashOp_Idle) {
        return; // Keep what is already known
    }

    memset(banks, 0, sizeof(banks));
    memset(isSameBlock, 0, sizeof(isSameBlock));
    isPrometheOSUsed = false;
    isSaveFailed     = false;
    XeniumBanks_setNextName(NULL);

    // Before the recovery bank, see Xenium_leaveRecoveryBank()
    Xenium_selectBank(FlashBank_Xenium1MBBank);
#ifdef DEV_FEATURES
    scanRegister = ReadFromIO(XENIUM_CONTROL);
    for (int i = 0; i < BLOCK_COUNT * 4; i++) {
        scanStart[i] = readBlock(i / 4, i % 4);
    }
#endif
    for (int i = 0; i < BLOCK_COUNT; i++) {
        blocks[i].isEmpty = areBlockEndsEmpty(i);
        blocks[i].isStart = false;
    }
    Xenium_selectBank(FlashBank_OSBank);

    Xenium_selectRecoveryBank();
    if (readPrometheOSList() == false) { // XeniumOS has something else there. Its settings can be left from before.
        readXeniumOSList();
    }
    Xenium_leaveRecoveryBank();

    if (isPrometheOSUsed == false) {
        checkBlocks();
    }
    isScanned = true;
}

void XeniumBanks_setContent(FlashBank bank, bool hasBIOS) {
    isSaveFailed = false;
    for (int i = 0; i < XENIUM_BANK_COUNT; i++) {
        if (xeniumBanks[i].bank != bank) {
            continue;
        }

        const int first = xeniumBanks[i].start / BLOCK_SIZE;
        const int last  = first + xeniumBanks[i].size / BLOCK_SIZE - 1;

        for (int block = first; block <= last; block++) {
            blocks[block].isEmpty = hasBIOS == false;
            blocks[block].isStart = hasBIOS && block == first;
            for (int other = 0; other < BLOCK_COUNT; other++) {
                isSameBlock[block][other] = false;
                isSameBlock[other][block] = false;
            }
        }

        // What was there is gone, with its name
        for (int other = 0; other < XENIUM_BANK_COUNT; other++) {
            if (isInside(other, i) || isInside(i, other)) {
                memset(&banks[other], 0, sizeof(banks[other]));
            }
        }
        if (isPrometheOSUsed) {
            if (hasBIOS) {
                addToList(i, nextName);
            }
            isSaveFailed = savePrometheOSList(i, hasBIOS) == false;
        }
        banks[i].isListed = hasBIOS;
    }
}

static bool hasBIOS(int bank) {
    if (banks[bank].isListed || isPrometheOSUsed) {
        return banks[bank].isListed;
    }
    if (isMirrored(bank) == false && (isSingleBIOS(bank) == false || isContinuation(xeniumBanks[bank].start / BLOCK_SIZE))) {
        return false;
    }

    for (int i = 0; i < XENIUM_BANK_COUNT; i++) {
        if (i == bank) {
            continue;
        }
        if (banks[i].isListed) {
            if (isInside(bank, i)) {
                return false;
            }
            // Could have been flashed over the start of this one, but not over the rest.
            if (isInside(i, bank) && (xeniumBanks[i].start != xeniumBanks[bank].start || isMirrored(bank))) {
                return false;
            }
        }
        if (isInside(bank, i) && isMirrored(i)) {
            const int copy = findBank(xeniumBanks[bank].start ^ (xeniumBanks[i].size / 2), xeniumBanks[bank].size);

            // The same BIOS is already reported
            if ((copy >= 0 && banks[copy].isListed) || (Xenium_isUsedByOS(xeniumBanks[i].bank) == false && hasBIOS(i))) {
                return false;
            }
        }
    }
    return true;
}

// The console needs both ends of a BIOS to start. Also known for what was erased, even if the banks weren't checked.
static bool canStart(int bank) {
    const int first = xeniumBanks[bank].start / BLOCK_SIZE;
    const int last  = first + xeniumBanks[bank].size / BLOCK_SIZE - 1;

    return Xenium_isUsedByOS(xeniumBanks[bank].bank) == false && blocks[first].isEmpty == false && blocks[last].isEmpty == false;
}

bool XeniumBanks_hasBIOS(FlashBank bank) {
    for (int i = 0; i < XENIUM_BANK_COUNT; i++) {
        if (xeniumBanks[i].bank == bank) {
            return canStart(i) && (isScanned == false || hasBIOS(i));
        }
    }
    return false;
}

bool XeniumBanks_isInMenu(FlashBank bank) {
    for (int i = 0; i < XENIUM_BANK_COUNT; i++) {
        if (xeniumBanks[i].bank == bank && bank == LPCmodSettings.OSsettings.activeBank && canStart(i)) {
            return true;
        }
    }
    return XeniumBanks_hasBIOS(bank);
}

const char* XeniumBanks_getName(FlashBank bank) {
    for (int i = 0; i < XENIUM_BANK_COUNT; i++) {
        if (xeniumBanks[i].bank == bank && banks[i].isListed && banks[i].name[0] != '\0') {
            return banks[i].name;
        }
    }
    return NULL;
}

#ifdef DEV_FEATURES
// Of what isn't empty in the selected bank
static void printContent(const char* view, uint32_t start) {
    uint32_t count = 0, first = 0;

    for (uint32_t i = 0; i < BLOCK_SIZE; i++) {
        if (FlashLowLevel_ReadByte(start + i) != 0xFF) {
            if (count == 0) {
                first = i;
            }
            count++;
        }
    }
    printk("  %s:%u", view, count);
    if (count != 0) {
        printk(" @%05X=%02X", first, FlashLowLevel_ReadByte(start + first));
    }
}

void XeniumBanks_print(void) {
    if (Flash_getProgress().currentFlashOp != FlashOp_Idle) {
        return;
    }

    printk("\nChecked:%u  Power button:%02X  XBE:%u  PrometheOS:%u", isScanned, LPCmodSettings.OSsettings.activeBank, isXBE(), isPrometheOSUsed);
    printk("\nBytes that aren't FF, with the 1MB bank and the 256KB one:");
    for (int i = 0; i < BLOCK_COUNT; i++) {
        printk("\n%u %s", i + 1, blocks[i].isEmpty ? "empty" : blocks[i].isStart ? "start"
                                                                                 : "data ");
        Xenium_selectBank(FlashBank_Xenium1MBBank);
        printContent("1MB", i * BLOCK_SIZE);
        Xenium_selectBank(xeniumBanks[findBank(i * BLOCK_SIZE, BLOCK_SIZE)].bank);
        printContent("256KB", 0);
    }
    Xenium_selectBank(FlashBank_OSBank);

    printk("\nAt startup: %02X ", scanRegister);
    for (int i = 0; i < BLOCK_COUNT * 4; i++) {
        printk("%s%02X", i % 4 == 0 ? " " : "", scanStart[i]);
    }

    for (int i = 0; i < XENIUM_BANK_COUNT; i++) {
        printk("\n%s: menu:%u BIOS:%u list:%u in use:%u", xeniumBanks[i].name, XeniumBanks_isInMenu(xeniumBanks[i].bank),
               XeniumBanks_hasBIOS(xeniumBanks[i].bank), banks[i].isListed, Xenium_isUsedByOS(xeniumBanks[i].bank));
    }
}
#endif
