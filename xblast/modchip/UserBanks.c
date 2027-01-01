// SPDX-License-Identifier: GPL-2.0-or-later

#include "UserBanks.h"
#include "FlashDriver.h"
#include "FlashLowLevel.h"
#include "ModchipBanks.h"
#include "ModchipControl.h"
#include "OSImage.h"
#include "PrometheOS.h"
#include "XeniumOS.h"
#include "string.h"
#include "xblast/HardwareIdentifier.h"
#ifdef DEV_FEATURES
#include "lib/misc/print.h"
#endif

// The user banks are in groups of 1MB, with 7 banks in each one. A Xenium can have one more, of 512KB. A block is the smallest bank.
#define BLOCK_SIZE      (256 * 1024)
#define BLOCKS_PER_MB   4
#define BLOCK_COUNT_MAX 16

static struct {
    bool isListed; // By PrometheOS or XeniumOS, or flashed since startup
    char name[USER_BANK_NAME_SIZE + 1];
} banks[USER_BANK_COUNT_MAX]; // Same order as getUserBank()

static struct {
    bool    isEmpty;
    bool    isStart; // Of a BIOS
    bool    hasOS;   // XBlast OS, always as big as a block
    uint8_t osHash[16];
} blocks[BLOCK_COUNT_MAX];

static bool           isSameBlock[BLOCK_COUNT_MAX][BLOCK_COUNT_MAX]; // Only the ones that can be mirrored
static bool           isScanned;
static bool           isSaveFailed;
static PrometheOSList prometheOSList; // Trusted: it has all the banks, and is updated
static char           nextName[NEXT_NAME_SIZE + 1];

#ifdef DEV_FEATURES
#define SCAN_BYTES 4

// What the last check read, to compare with what is read later
static uint8_t scanRegister;
static uint8_t scanStart[BLOCK_COUNT_MAX][SCAN_BYTES]; // First bytes of each block

static uint8_t readBankRegister(void) {
    return ReadFromIO(isModxo() ? MODXO_BANK : XENIUM_CONTROL);
}
#endif

int UserBanks_find(uint32_t start, uint32_t size) {
    for (int i = 0; i < getUserBankCount(); i++) {
        if (getUserBank(i)->start == start && getUserBank(i)->size == size) {
            return i;
        }
    }
    return -1;
}

void UserBanks_addToList(int bank, const char* name) {
    if (banks[bank].isListed) {
        return;
    }
    banks[bank].isListed = true;
    for (int i = 0; i < USER_BANK_NAME_SIZE && name[i] != '\0'; i++) {
        banks[bank].name[i] = (name[i] >= ' ' && name[i] <= '~') ? name[i] : '?';
    }
}

void UserBanks_clearList(void) {
    memset(banks, 0, sizeof(banks));
}

static void setNextName(const char* name, uint32_t length) {
    if (length > NEXT_NAME_SIZE) {
        length = NEXT_NAME_SIZE;
    }
    for (uint32_t i = 0; i < length; i++) {
        const char c = name[i];

        // The web page of PrometheOS doesn't expect quotes and backslashes
        nextName[i]  = (c >= ' ' && c <= '~' && c != '"' && c != '\\') ? c : '_';
    }
    nextName[length] = '\0';
}

void UserBanks_setNextName(const char* name) {
    if (name == NULL || name[0] == '\0') {
        name = "BIOS";
    }
    setNextName(name, strlen(name));
}

void UserBanks_setNextNameFromFile(const char* fileName) {
    uint32_t length = strlen(fileName);

    for (uint32_t i = 1; fileName[i - 1] != '\0'; i++) {
        if (fileName[i] == '.') {
            length = i;
        }
    }
    if (length == 0) {
        UserBanks_setNextName(NULL);
    } else {
        setNextName(fileName, length);
    }
}

const char* UserBanks_getNextName(void) {
    return nextName;
}

bool UserBanks_isSaveFailed(void) {
    return isSaveFailed;
}

// Counted from the first user bank
static int getFirstBlock(int bank) {
    return (getUserBank(bank)->start - getUserBank(0)->start) / BLOCK_SIZE;
}

static int getBlockCount(void) {
    const int last = getUserBankCount() - 1; // Nothing is after it

    return getFirstBlock(last) + getUserBank(last)->size / BLOCK_SIZE;
}

// If PrometheOS and XeniumOS can have it in their lists
static bool canBeListed(int bank) {
    return getUserBank(bank)->bank != FlashBank_Xenium512Bank3;
}

// Then the bank has a BIOS only if the list says so
static bool isListTrusted(int bank) {
    return prometheOSList == PrometheOSList_Trusted && canBeListed(bank);
}

static int findBankAt(int firstBlock, int blockCount) {
    return UserBanks_find(getUserBank(0)->start + firstBlock * BLOCK_SIZE, blockCount * BLOCK_SIZE);
}

// The biggest bank that has this block
static void selectMB(int block) {
    const int firstBlock = block / BLOCKS_PER_MB * BLOCKS_PER_MB;
    int       bank       = findBankAt(firstBlock, BLOCKS_PER_MB);

    if (bank < 0) {
        bank = findBankAt(firstBlock, BLOCKS_PER_MB / 2); // The last one of a Xenium
    }
    switchOSBank(getUserBank(bank)->bank);
}

// The MB of this block has to be selected
static uint8_t readBlock(int block, uint32_t offset) {
    return FlashLowLevel_ReadByte(block % BLOCKS_PER_MB * BLOCK_SIZE + offset);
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

// The MB of this block has to be selected
static void checkForOS(int block) {
    struct BiosIdentifier id;

    for (uint32_t i = 0; i < sizeof(id); i++) {
        ((uint8_t*)&id)[i] = readBlock(block, BLOCK_SIZE - sizeof(id) + i);
    }
    blocks[block].hasOS = OSImage_isXBlastOS(&id);
    memcpy(blocks[block].osHash, id.MD5Hash, sizeof(id.MD5Hash));
}

// Only in the same MB
static void compareBlocks(int first, int second) {
    if (blocks[first].isEmpty || blocks[second].isEmpty) {
        return;
    }
    for (uint32_t i = 0; i < BLOCK_SIZE; i++) {
        if (readBlock(first, i) != readBlock(second, i)) {
            return;
        }
    }
    isSameBlock[first][second] = true;
}

static bool isInside(int bank, int biggerBank) {
    return getUserBank(bank)->start >= getUserBank(biggerBank)->start &&
           getUserBank(bank)->start + getUserBank(bank)->size <= getUserBank(biggerBank)->start + getUserBank(biggerBank)->size;
}

// Nothing else starts in the middle, and the end of the BIOS is there. That's where the console starts from.
static bool isSingleBIOS(int bank) {
    const int first = getFirstBlock(bank);
    const int last  = first + getUserBank(bank)->size / BLOCK_SIZE - 1;

    for (int i = first + 1; i <= last; i++) {
        if (blocks[i].isStart) {
            return false;
        }
    }
    return blocks[first].isEmpty == false && blocks[last].isEmpty == false;
}

// A smaller BIOS, repeated to fill the bank
static bool isMirrored(int bank) {
    const int first = getFirstBlock(bank);

    switch (getUserBank(bank)->size / BLOCK_SIZE) {
    case 2:
        return isSameBlock[first][first + 1];
    case 4:
        return isSameBlock[first][first + 2] && isSameBlock[first + 1][first + 3] &&
               (isSameBlock[first][first + 1] || isSingleBIOS(findBankAt(first, 2)));
    default:
        return false;
    }
}

// Seems to be the rest of a BIOS that starts in another block
static bool isContinuation(int block) {
    if (block % BLOCKS_PER_MB == 0 || blocks[block].isStart || blocks[block - 1].isEmpty) {
        return false;
    }
    return block % 2 == 1 || isSingleBIOS(findBankAt(block / BLOCKS_PER_MB * BLOCKS_PER_MB, BLOCKS_PER_MB));
}

// Reads the whole MB several times
static void checkMB(int firstBlock) {
    selectMB(firstBlock);
    for (int i = firstBlock; i < firstBlock + BLOCKS_PER_MB; i++) {
        blocks[i].isEmpty = isBlockEmpty(i);
        blocks[i].isStart = blocks[i].isEmpty == false && (blocks[i].hasOS || isBIOSStart(i));
    }
    compareBlocks(firstBlock, firstBlock + 1);
    compareBlocks(firstBlock + 2, firstBlock + 3);
    compareBlocks(firstBlock, firstBlock + 2);
    compareBlocks(firstBlock + 1, firstBlock + 3);
}

// The lists that aren't trusted don't know what was flashed by something else. The blocks have to be checked before.
static void removeWrongBanks(void) {
    for (int i = 0; i < getUserBankCount(); i++) {
        if (isSingleBIOS(i) == false && isMirrored(i) == false) {
            banks[i].isListed = false;
        }
    }
}

// Not the last bank of a Xenium. It has no smaller ones, so UserBanks_scan() already knows enough.
static void checkBlocks(void) {
    for (int i = 0; i + BLOCKS_PER_MB <= getBlockCount(); i += BLOCKS_PER_MB) {
        checkMB(i);
    }
    switchOSBank(FlashBank_OSBank);
    removeWrongBanks();
}

static bool hasNoList(void) {
    return prometheOSList == PrometheOSList_None || prometheOSList == PrometheOSList_Damaged;
}

// If it went wrong at startup, what is flashed wouldn't be saved, and would be missing from the menu after a restart.
static void retryList(void) {
    if (hasNoList()) {
        prometheOSList = PrometheOS_readList();
        if (prometheOSList == PrometheOSList_Unknown && isScanned) {
            removeWrongBanks();
        }
    }
}

void UserBanks_scan(void) {
    if (Flash_getProgress().currentFlashOp != FlashOp_Idle) {
        return; // Keep what is already known
    }

    UserBanks_clearList();
    memset(isSameBlock, 0, sizeof(isSameBlock));
    prometheOSList = PrometheOSList_None;
    isSaveFailed   = false;
    UserBanks_setNextName(NULL);
    if (getUserBankCount() == 0) {
        return; // A Modxo with a small flash chip
    }

#ifdef DEV_FEATURES
    selectMB(0);
    scanRegister = readBankRegister();
#endif
    for (int i = 0; i < getBlockCount(); i++) {
        selectMB(i);
        blocks[i].isEmpty = areBlockEndsEmpty(i);
        checkForOS(i);
        blocks[i].isStart = blocks[i].isEmpty == false && (blocks[i].hasOS || isBIOSStart(i));
#ifdef DEV_FEATURES
        for (int j = 0; j < SCAN_BYTES; j++) {
            scanStart[i][j] = readBlock(i, j);
        }
#endif
    }
    switchOSBank(FlashBank_OSBank);

    prometheOSList = PrometheOS_readList();
    if (hasNoList() && isXenium()) { // XeniumOS has something else there. Its settings can be left from before.
        XeniumOS_readList();
    }
    if (prometheOSList != PrometheOSList_Trusted) {
        checkBlocks();
    }
    isScanned = true;
}

void UserBanks_setContent(FlashBank bank, bool hasBIOS) {
    isSaveFailed = false;
    for (int i = 0; i < getUserBankCount(); i++) {
        if (getUserBank(i)->bank != bank) {
            continue;
        }

        const int first = getFirstBlock(i);
        const int last  = first + getUserBank(i)->size / BLOCK_SIZE - 1;

        retryList();
        for (int block = first; block <= last; block++) {
            blocks[block].isEmpty = hasBIOS == false;
            blocks[block].isStart = hasBIOS && block == first;
            selectMB(block);
            checkForOS(block);
            for (int other = 0; other < BLOCK_COUNT_MAX; other++) {
                isSameBlock[block][other] = false;
                isSameBlock[other][block] = false;
            }
        }

        switchOSBank(FlashBank_OSBank);

        // What was there is gone, with its name
        for (int other = 0; other < getUserBankCount(); other++) {
            if (isInside(other, i) || isInside(i, other)) {
                memset(&banks[other], 0, sizeof(banks[other]));
            }
        }
        if (isListTrusted(i) && hasBIOS) {
            UserBanks_addToList(i, nextName);
        }
        if (canBeListed(i) && (prometheOSList == PrometheOSList_Trusted || prometheOSList == PrometheOSList_Damaged)) {
            isSaveFailed = PrometheOS_saveList(i, hasBIOS) == false;
        }
        banks[i].isListed = hasBIOS;
    }
}

static bool hasBIOS(int bank) {
    if (banks[bank].isListed || isListTrusted(bank)) {
        return banks[bank].isListed;
    }
    if (canBeListed(bank) == false) {
        return blocks[getFirstBlock(bank)].isStart; // Without that, it can be what's left of XeniumOS
    }
    if (isMirrored(bank) == false && (isSingleBIOS(bank) == false || isContinuation(getFirstBlock(bank)))) {
        return false;
    }

    for (int i = 0; i < getUserBankCount(); i++) {
        if (i == bank) {
            continue;
        }
        if (banks[i].isListed) {
            if (isInside(bank, i)) {
                return false;
            }
            // Could have been flashed over the start of this one, but not over the rest.
            if (isInside(i, bank) && (getUserBank(i)->start != getUserBank(bank)->start || isMirrored(bank))) {
                return false;
            }
        }
        if (isInside(bank, i) && isMirrored(i)) {
            const int copy = UserBanks_find(getUserBank(bank)->start ^ (getUserBank(i)->size / 2), getUserBank(bank)->size);

            // The same BIOS is already reported
            if ((copy >= 0 && banks[copy].isListed) || (isUsedByOS(getUserBank(i)->bank) == false && hasBIOS(i))) {
                return false;
            }
        }
    }
    return true;
}

// The console needs both ends of a BIOS to start. Also known for what was erased, even if the banks weren't checked.
static bool canStart(int bank) {
    const int first = getFirstBlock(bank);
    const int last  = first + getUserBank(bank)->size / BLOCK_SIZE - 1;

    return isUsedByOS(getUserBank(bank)->bank) == false && blocks[first].isEmpty == false && blocks[last].isEmpty == false;
}

bool UserBanks_hasBIOS(FlashBank bank) {
    for (int i = 0; i < getUserBankCount(); i++) {
        if (getUserBank(i)->bank == bank) {
            return canStart(i) && (isScanned == false || hasBIOS(i));
        }
    }
    return false;
}

// XBlast OS and nothing else, repeated in a bigger bank
static bool isOSBank(int bank) {
    const int first = getFirstBlock(bank);
    const int last  = first + getUserBank(bank)->size / BLOCK_SIZE - 1;

    for (int i = first; i <= last; i++) {
        if (blocks[i].hasOS == false || memcmp(blocks[i].osHash, blocks[first].osHash, sizeof(blocks[i].osHash)) != 0) {
            return false;
        }
    }
    return true;
}

// XBlast OS is there, but the list doesn't have it
static bool isMissingOS(int bank) {
    if (banks[bank].isListed || canStart(bank) == false || isOSBank(bank) == false) {
        return false;
    }
    for (int i = 0; i < getUserBankCount(); i++) {
        if (i == bank || isOSBank(i) == false) {
            continue;
        }
        // The same one is already reported
        if (banks[i].isListed && canStart(i) && (isInside(bank, i) || isInside(i, bank))) {
            return false;
        }
        if (isInside(bank, i) && isMissingOS(i)) {
            return false;
        }
    }
    return true;
}

bool UserBanks_isInMenu(FlashBank bank) {
    if (isUserBank(bank) && getStartUserBank() == findUserBank(bank)) {
        return true;
    }
    for (int i = 0; i < getUserBankCount(); i++) {
        if (getUserBank(i)->bank != bank) {
            continue;
        }
        if (bank == xblastSettings.OSsettings.activeBank && canStart(i)) {
            return true;
        }
        if (prometheOSList == PrometheOSList_Trusted && isMissingOS(i)) { // Without this list, hasBIOS() finds it
            return true;
        }
    }
    return UserBanks_hasBIOS(bank);
}

const char* UserBanks_getName(FlashBank bank) {
    for (int i = 0; i < getUserBankCount(); i++) {
        if (getUserBank(i)->bank != bank) {
            continue;
        }
        if (banks[i].isListed && banks[i].name[0] != '\0') {
            return banks[i].name;
        }
        if (isOSBank(i)) {
            return PROG_NAME;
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

void UserBanks_print(void) {
    if (Flash_getProgress().currentFlashOp != FlashOp_Idle) {
        return;
    }

    printk("\nChecked:%u  Power button:%02X  XBE:%u  List:%u", isScanned, xblastSettings.OSsettings.activeBank, isXBE(), prometheOSList);
    printk("\nBytes that aren't FF, with the 1MB bank and the 256KB one:");
    for (int i = 0; i < getBlockCount(); i++) {
        printk("\n%u %s", i + 1, blocks[i].isEmpty ? "empty" : blocks[i].isStart ? "start"
                                                                                 : "data ");
        selectMB(i);
        printContent("1MB", i % BLOCKS_PER_MB * BLOCK_SIZE);
        if (findBankAt(i, 1) >= 0) { // The last bank of a Xenium has no smaller ones
            switchOSBank(getUserBank(findBankAt(i, 1))->bank);
            printContent("256KB", 0);
        }
    }
    switchOSBank(FlashBank_OSBank);

    printk("\nAt startup: %02X ", scanRegister);
    for (int i = 0; i < getBlockCount(); i++) {
        printk(" ");
        for (int j = 0; j < SCAN_BYTES; j++) {
            printk("%02X", scanStart[i][j]);
        }
    }

    for (int i = 0; i < getUserBankCount(); i++) {
        printk("\n%s: menu:%u BIOS:%u list:%u in use:%u", getUserBank(i)->name, UserBanks_isInMenu(getUserBank(i)->bank),
               UserBanks_hasBIOS(getUserBank(i)->bank), banks[i].isListed, isUsedByOS(getUserBank(i)->bank));
    }
}
#endif
