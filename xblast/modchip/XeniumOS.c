// SPDX-License-Identifier: GPL-2.0-or-later

#include "XeniumOS.h"
#include "FlashLowLevel.h"
#include "ModchipBanks.h"
#include "UserBanks.h"
#include "Xenium.h"
#include "md5.h"
#include "stdlib.h"
#include "string.h"

// Settings of XeniumOS: size of the text (32 bits), its MD5 in hexadecimal, 0, then a "Key=value" text.
// VirtualBank<n> is an entry of its menu. The user can add and remove them, whatever is in flash.
#define XENIUMOS_OFFSET      (0x1FC000 - 0x1C0000)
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
        for (int bank = 0; bank < getUserBankCount(); bank++) {
            // The other half of 4MB modchips has bigger values
            if (items[i].type == XENIUMOS_TYPE_FLASH && items[i].bank == xeniumBanks[bank].bank - XENIUM_BANK_FLAG) {
                UserBanks_addToList(bank, items[i].name);
            }
        }
    }
}

void XeniumOS_readList(void) {
    Xenium_selectBank(FlashBank_XeniumRecovery);
    readXeniumOSList();
    Xenium_selectBank(FlashBank_OSBank);
}
