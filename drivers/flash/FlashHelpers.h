// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * FlashHelpers.h
 *
 *  Created on: Jul 3, 2017
 *      Author: cromwelldev
 */

#ifndef FLASHHELPERS_H_
#define FLASHHELPERS_H_

#include <stdbool.h>
#include <stdint.h>

// What a chip understands, see FlashLowLevel.c
typedef enum {
    FLASH_29XXX,     // Erased in blocks of 64KB
    FLASH_29XXX_4KB, // Same commands, but can also be erased in sectors of 4KB
    FLASH_28XXX,     // Other commands. Erased in blocks of 64KB.
    FLASH_MODXO      // No commands. The modchip erases and writes sectors of 4KB, see Modxo.h.
} FlashKind;

typedef struct {
    uint8_t   manufacturerId;
    uint8_t   deviceId;
    char      name[32];
    uint32_t  size; // In bytes
    FlashKind kind;
} FlashType;

typedef struct {
    FlashType type;
    char      problem[256]; // What the chip reported, or an empty text
} FlashDevice;

// The last one that was found
extern FlashDevice flashDevice;

typedef enum {
    FlashOp_Idle,
    FlashOp_PendingOp,
    FlashOp_EraseInProgress,
    FlashOp_WriteInProgress,
    FlashOp_VerifyInProgress,
    FlashOp_ReadInProgress,
    FlashOp_Completed,
    FlashOp_Error
} FlashOp;

typedef enum {
    FlashErrorcodes_NoError = 0U,
    FlashErrorcodes_UserAbort,
    FlashErrorcodes_FailedErase,
    FlashErrorcodes_FailedProgram,
    FlashErrorcodes_FailedVerify,
    FlashErrorcodes_UnknownFlash,
    FlashErrorcodes_WriteProtect,
    FlashErrorcodes_FileSizeError,
    FlashErrorcodes_InvalidUpdateFile,
    FlashErrorcodes_MD5Mismatch,
    FlashErrorcodes_FlashContentError,
    FlashErrorcodes_DowngradeWarning,
    FlashErrorcodes_BankSwitchFailed,
    FlashErrorcodes_UndefinedError
} FlashErrorcodes;


#endif /* FLASHHELPERS_H_ */
