// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * FlashDriver.h
 *
 *  Created on: Dec 5, 2016
 *      Author: cromwelldev
 */

#ifndef FLASHDRIVER_H_
#define FLASHDRIVER_H_

#include "BiosIdentifier.h"
#include "FlashHelpers.h"
#include "lpcmod_v1.h"
#include "xblast/settings/xblastSettingsDefs.h"

typedef enum {
    FlashTask_NoTask,
    FlashTask_WriteBios,
    FlashTask_ReadBios,
    FlashTask_WriteSettings
} FlashTask;

typedef struct
{
    FlashOp         currentFlashOp;
    FlashTask       currentFlashTask;
    uint8_t         progressInPercent;
    uint8_t         verifiedInPercent; // The parts that are done, see startPart()
    bool            isFinalCheck;      // All the parts are done, and verified once more
    FlashErrorcodes flashErrorCode;
} FlashProgress;

// Call at system init
void                  Flash_Init(void);

// Does the next step of the job. Call it until the job is completed or in error.
void                  Flash_executeFlashFSM(void);

// Call once operation is over
void                  Flash_freeFlashFSM(void);

void                  Flash_forceUserAbort(void);

// Put a write job in error, for the UI to report it
void                  Flash_forceError(FlashErrorcodes errorCode);

// Check that the split TSOP banks can be selected. To call before flashing one of them.
// verified is false when both banks have the same content, there is no way to tell in that case.
FlashErrorcodes       Flash_checkTSOPBanks(FlashBank target, bool* verified);

FlashProgress         Flash_getProgress(void);

// How many parts of 256KB the current job has
uint32_t              Flash_getPartCount(void);

// Fills flashDevice. Returns false if no known chip is found, or during a job.
bool                  Flash_ReadDeviceInfo(void);

// Initiates a read operation of the bank, that must already be selected. Call regularly after to get operation state
FlashProgress         Flash_ReadBIOSBank(FlashBank bank);
// Call once read is over, before Flash_freeFlashFSM(). The buffer stays valid until the next flash operation.
uint32_t              getBiosBuffer(const uint8_t** const output);

// Write calls. An image that's too small for its bank gets repeated.
// XBlast OS goes to its own bank (FlashBank_OSBank), or the main or recovery bank of a Xenium. Keeps the settings, but
// never stores them in the recovery bank.
FlashProgress         Flash_XBlastOSBankFlash(const uint8_t* image, uint32_t size, FlashBank bank, bool skipChecks);
FlashProgress         Flash_XBlastUserBankFlash(const uint8_t* image, uint32_t size, FlashBank bank);
FlashProgress         Flash_SimpleBIOSBankFlash(const uint8_t* image, uint32_t size); // The whole chip

// If Flash_eraseUserBank() accepts it. Never the bank of XBlast OS, or the TSOP: the console needs one to start.
bool                  Flash_canEraseBank(FlashBank bank);
// Same as a write call, but leaves the bank empty.
FlashProgress         Flash_eraseUserBank(FlashBank bank);

// Into LPCmodSettings. Returns false if there are none, it has the default ones then.
bool                  bootReadXBlastOSSettings(void);

FlashProgress         Flash_SaveXBlastOSSettings(void);

struct BiosIdentifier getBiosIdentifierFromFlash(void);

#ifdef DEV_FEATURES
uint32_t getBiosBufferSize(void);
uint32_t getStartingOffset(void);
uint32_t getCurrentAddr(void);
uint32_t getEraseSequenceMethod(void);
uint32_t getEraseTries(void);
#endif

#endif /* FLASHDRIVER_H_ */
