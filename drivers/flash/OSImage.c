// SPDX-License-Identifier: GPL-2.0-or-later

// From FlashDriver.c by cromwelldev

#include "OSImage.h"
#include "config.h"
#include "md5.h"
#include "string.h"
#include "xblast/modchip/xblastDebug.h"
#include "xblast/settings/xblastSettingsDefs.h"

#define SECTOR_SIZE (4 * 1024)
#define BLOCK_SIZE  (64 * 1024)

bool OSImage_isXBlastOS(const struct BiosIdentifier* id) {
    return strncmp(id->Name, PROG_NAME, strlen(PROG_NAME)) == 0;
}

FlashErrorcodes OSImage_check(const uint8_t* image, uint32_t size) {
    const struct BiosIdentifier* id = (const struct BiosIdentifier*)(image + OS_IMAGE_SIZE - sizeof(struct BiosIdentifier));
    uint32_t                     hashedSize;
    uint8_t                      hash[16];
    MD5_CTX                      context;

    if (size != OS_IMAGE_SIZE) {
        debugSPIPrint(DEBUG_FLASH_DRIVER, "Incorrect image file size. Aborting.\n");
        return FlashErrorcodes_FileSizeError;
    }
    if (OSImage_isXBlastOS(id) == false) {
        debugSPIPrint(DEBUG_FLASH_DRIVER, "Not an image of XBlast OS. Aborting.\n");
        return FlashErrorcodes_InvalidUpdateFile;
    }

    if (id->HeaderVersion == HeaderVersionV2) {
        hashedSize = id->BiosSize;
    } else if (id->HeaderVersion == HeaderVersionV1) {
        hashedSize = OS_IMAGE_SIZE - SECTOR_SIZE;
    } else {
        debugSPIPrint(DEBUG_FLASH_DRIVER, "Unknown BiosIdentifier version %u. Aborting.\n", id->HeaderVersion);
        return FlashErrorcodes_InvalidUpdateFile;
    }
    if (hashedSize > OS_IMAGE_SIZE) {
        debugSPIPrint(DEBUG_FLASH_DRIVER, "The BIOS is larger than the file. Aborting.\n");
        return FlashErrorcodes_InvalidUpdateFile;
    }

    MD5_Init(&context);
    MD5_Update(&context, image, hashedSize);
    MD5_Final(hash, &context);
    if (memcmp(hash, id->MD5Hash, sizeof(hash)) != 0) {
        debugSPIPrint(DEBUG_FLASH_DRIVER, "MD5 value mismatch!\n");
        return FlashErrorcodes_MD5Mismatch;
    }

    return id->HeaderVersion == HeaderVersionV1 ? FlashErrorcodes_DowngradeWarning : FlashErrorcodes_NoError;
}

uint32_t OSImage_getSettingsOffset(const struct BiosIdentifier* id) {
    uint32_t offset;

    debugSPIPrint(DEBUG_FLASH_DRIVER, "HeaderVersion=%u  Option1=%u  BiosSize=%u\n", id->HeaderVersion, id->Option1, id->BiosSize);

    // It's the same for both versions
    if (id->HeaderVersion != HeaderVersionV1 && id->HeaderVersion != HeaderVersionV2) {
        return 0;
    }
    if (OSImage_isXBlastOS(id) == false || (id->Option1 & Option1_SaveSettingsLocationBit) == 0 || id->BiosSize >= OS_IMAGE_SIZE) {
        return 0;
    }

    // Always in the last 64KB, some chips can't erase less than that
    if (id->BiosSize < OS_IMAGE_SIZE - BLOCK_SIZE) {
        return OS_IMAGE_SIZE - BLOCK_SIZE;
    }

    // Next 4KB sector after the BIOS, if there is room left before the BiosIdentifier
    offset = (id->BiosSize + SECTOR_SIZE - 1) & ~(SECTOR_SIZE - 1);
    if (offset + sizeof(XBlastSettings) > OS_IMAGE_SIZE - sizeof(struct BiosIdentifier)) {
        return 0;
    }
    return offset;
}
