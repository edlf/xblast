/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#include "XeniumBanks.h"
#include "FlashDriver.h"
#include "FlashLowLevel.h"
#include "lib/misc/crc32.h"
#include "md5.h"
#include "stdlib.h"
#include "string.h"
#ifdef DEV_FEATURES
#include "BootLPCMod.h"
#include "lib/cromwell/cromString.h"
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
static unsigned char scanRegister;
static unsigned char scanStart[BLOCK_COUNT * 4]; // First bytes of each block
#endif

static int findBank(unsigned int start, unsigned int size) {
    for (int i = 0; i < XENIUM_BANK_COUNT; i++) {
        if (xeniumBanks[i].start == start && xeniumBanks[i].size == size) {
            return i;
        }
    }
    return -1;
}

static void addToList(int bank, const char *name) {
    if (banks[bank].isListed) {
        return;
    }
    banks[bank].isListed = true;
    for (int i = 0; i < NAME_SIZE && name[i] != '\0'; i++) {
        banks[bank].name[i] = (name[i] >= ' ' && name[i] <= '~') ? name[i] : '?';
    }
}

// Settings of PrometheOS: CRC32 of what follows, version (major, minor, patch, unused), then an entry for each
// 256KB block. What comes after the entries changes with each version.
#define PROMETHEOS_OFFSET      (0x1F8000 - RECOVERY_START)
#define PROMETHEOS_MAX_SIZE    (8 * 1024) // The flash sector it's in
#define PROMETHEOS_HEADER_SIZE 8

typedef struct {
    unsigned char firstMinor; // Of version 1.x
    unsigned char entryCount;
    unsigned char entrySize;
    unsigned char slotsOffset; // Number of blocks the BIOS uses. 0: no BIOS starts in this block.
    unsigned char nameOffset;
} PrometheOSFormat;

// Newest first. The checksum of the versions before these can't be verified.
static const PrometheOSFormat prometheOSFormats[] = {
    {4, 16, 68, 1, 4},
    {2,  4, 44, 1, 2},
};

static unsigned char readPrometheOS(unsigned int offset) {
    return FlashLowLevel_ReadByte(PROMETHEOS_OFFSET + offset);
}

static bool isPrometheOSValid(const PrometheOSFormat *format) {
    const unsigned int minSize  = PROMETHEOS_HEADER_SIZE + format->entryCount * format->entrySize;
    unsigned int       checksum = 0;
    unsigned int       state    = 0xFFFFFFFF;

    for (int i = 3; i >= 0; i--) {
        checksum = (checksum << 8) | readPrometheOS(i);
    }

    // The total size isn't saved, and depends on the version.
    for (unsigned int i = 4; i < PROMETHEOS_MAX_SIZE; i++) {
        state = crc32update(state, readPrometheOS(i));
        if (i + 1 >= minSize && ~state == checksum) {
            return true;
        }
    }
    return false;
}

static bool readPrometheOSList(void) {
    const PrometheOSFormat *format = NULL;
    char                    name[NAME_SIZE + 1];

    for (int i = 0; i < sizeof(prometheOSFormats) / sizeof(prometheOSFormats[0]) && format == NULL; i++) {
        if (readPrometheOS(4) == 1 && readPrometheOS(5) >= prometheOSFormats[i].firstMinor) {
            format = &prometheOSFormats[i];
        }
    }
    if (format == NULL || isPrometheOSValid(format) == false) {
        return false;
    }

    for (int block = 0; block < BLOCK_COUNT; block++) {
        const unsigned int entry = PROMETHEOS_HEADER_SIZE + block * format->entrySize;
        const int          bank  = findBank(block * BLOCK_SIZE, readPrometheOS(entry + format->slotsOffset) * BLOCK_SIZE);

        if (bank >= 0) {
            for (int i = 0; i < NAME_SIZE; i++) {
                name[i] = readPrometheOS(entry + format->nameOffset + i);
            }
            name[NAME_SIZE] = '\0';
            addToList(bank, name);
        }
    }
    return true;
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

static unsigned char readXeniumOS(unsigned int offset) {
    return FlashLowLevel_ReadByte(XENIUMOS_OFFSET + offset);
}

// Size of the text, 0 if it's not valid
static unsigned int getXeniumOSSize(void) {
    unsigned int  size = 0;
    unsigned char hash[16], byte;
    char          hexHash[33];
    MD5_CTX       context;

    for (int i = 3; i >= 0; i--) {
        size = (size << 8) | readXeniumOS(i);
    }
    if (size == 0 || size > XENIUMOS_MAX_SIZE - XENIUMOS_HEADER_SIZE) {
        return 0;
    }

    MD5Init(&context);
    for (unsigned int i = 0; i < size; i++) {
        byte = readXeniumOS(XENIUMOS_HEADER_SIZE + i);
        MD5Update(&context, &byte, 1);
    }
    MD5Final(hash, &context);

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

static void readXeniumOSLine(const char *line, XeniumOSItem *items) {
    const char *prefix = "VirtualBank";
    char       *field, *value;
    long        index;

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
    const unsigned int size = getXeniumOSSize();
    XeniumOSItem       items[XENIUMOS_ITEM_COUNT];
    char               line[64]; // Longer ones are cut, only the end of the name can be in there
    unsigned int       length = 0;

    memset(items, 0, sizeof(items));
    for (unsigned int i = 0; i < size; i++) {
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
static unsigned char readBlock(int block, unsigned int offset) {
    return FlashLowLevel_ReadByte(block * BLOCK_SIZE + offset);
}

static bool isBlockEmpty(int block) {
    for (unsigned int i = 0; i < BLOCK_SIZE; i += (i < 256 || i >= BLOCK_SIZE - 1024) ? 1 : 64) {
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
        const unsigned char opcode = readBlock(block, 0x80 + i * 9);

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
    for (unsigned int i = 0; i < BLOCK_SIZE; i++) {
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

void XeniumBanks_scan(void) {
    if (Flash_getProgress().currentFlashOp != FlashOp_Idle) {
        return; // Keep what is already known
    }

    memset(banks, 0, sizeof(banks));
    memset(isSameBlock, 0, sizeof(isSameBlock));

    Xenium_selectBank(FlashBank_Xenium1MBBank);
#ifdef DEV_FEATURES
    scanRegister = ReadFromIO(XENIUM_CONTROL);
    for (int i = 0; i < BLOCK_COUNT * 4; i++) {
        scanStart[i] = readBlock(i / 4, i % 4);
    }
#endif
    for (int i = 0; i < BLOCK_COUNT; i++) {
        blocks[i].isEmpty = isBlockEmpty(i);
        blocks[i].isStart = blocks[i].isEmpty == false && isBIOSStart(i);
    }
    isSameBlock[0][1] = compareBlocks(0, 1);
    isSameBlock[2][3] = compareBlocks(2, 3);
    isSameBlock[0][2] = compareBlocks(0, 2);
    isSameBlock[1][3] = compareBlocks(1, 3);
    Xenium_selectBank(FlashBank_OSBank);

    // Last, see Xenium_leaveRecoveryBank()
    Xenium_selectRecoveryBank();
    if (readPrometheOSList() == false) { // XeniumOS has something else there. Its settings can be left from before.
        readXeniumOSList();
    }
    Xenium_leaveRecoveryBank();

    // They don't know what was flashed by something else.
    for (int i = 0; i < XENIUM_BANK_COUNT; i++) {
        if (isSingleBIOS(i) == false && isMirrored(i) == false) {
            banks[i].isListed = false;
        }
    }
    isScanned = true;
}

void XeniumBanks_setContent(FlashBank bank, bool hasBIOS) {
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
        banks[i].isListed = hasBIOS;
    }
}

static bool hasBIOS(int bank) {
    if (banks[bank].isListed) {
        return true;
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

const char *XeniumBanks_getName(FlashBank bank) {
    for (int i = 0; i < XENIUM_BANK_COUNT; i++) {
        if (xeniumBanks[i].bank == bank && banks[i].isListed && banks[i].name[0] != '\0') {
            return banks[i].name;
        }
    }
    return NULL;
}

#ifdef DEV_FEATURES
// Of what isn't empty in the selected bank
static void printContent(const char *view, unsigned int start) {
    unsigned int count = 0, first = 0;

    for (unsigned int i = 0; i < BLOCK_SIZE; i++) {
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

    printk("\n           Checked:%u  Power button:%02X  XBE:%u", isScanned, LPCmodSettings.OSsettings.activeBank, isXBE());
    printk("\n           Bytes that aren't FF, with the 1MB bank and the 256KB one:");
    for (int i = 0; i < BLOCK_COUNT; i++) {
        printk("\n           %u %s", i + 1, blocks[i].isEmpty ? "empty" : blocks[i].isStart ? "start"
                                                                                            : "data ");
        Xenium_selectBank(FlashBank_Xenium1MBBank);
        printContent("1MB", i * BLOCK_SIZE);
        Xenium_selectBank(xeniumBanks[findBank(i * BLOCK_SIZE, BLOCK_SIZE)].bank);
        printContent("256KB", 0);
    }
    Xenium_selectBank(FlashBank_OSBank);

    printk("\n           At startup: %02X ", scanRegister);
    for (int i = 0; i < BLOCK_COUNT * 4; i++) {
        printk("%s%02X", i % 4 == 0 ? " " : "", scanStart[i]);
    }

    for (int i = 0; i < XENIUM_BANK_COUNT; i++) {
        printk("\n           %s: menu:%u BIOS:%u list:%u in use:%u", xeniumBanks[i].name, XeniumBanks_isInMenu(xeniumBanks[i].bank),
               XeniumBanks_hasBIOS(xeniumBanks[i].bank), banks[i].isListed, Xenium_isUsedByOS(xeniumBanks[i].bank));
    }
}
#endif
