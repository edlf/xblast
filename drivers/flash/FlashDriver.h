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
    FlashTask_WriteSettings,
    FlashTask_ReadSettings
} FlashTask;

typedef struct
{
    FlashOp         currentFlashOp;
    FlashTask       currentFlashTask;
    unsigned char   progressInPercent;
    FlashErrorcodes flashErrorCode;
} FlashProgress;

// Call at system init
void                  Flash_Init(void);

// Call perpetually
void                  Flash_executeFlashFSM(void);

// Call once operation is over
void                  Flash_freeFlashFSM(void);

void                  Flash_forceUserAbort(void);

// Put a write job in error, for the UI to report it
void                  Flash_forceError(FlashErrorcodes errorCode);

// Check that the split TSOP banks can be selected. To call before flashing one of them.
// verified is false when both banks have the same content, there is no way to tell in that case.
FlashErrorcodes       Flash_checkTSOPBanks(FlashBank target, bool *verified);

FlashProgress         Flash_getProgress(void);

// Read flash device info. Returns immediately
FlashProgress         Flash_ReadDeviceInfo(const OBJECT_FLASH **const output);

// Initiates a read operation of the bank, that must already be selected. Call regularly after to get operation state
FlashProgress         Flash_ReadBIOSBank(FlashBank bank);
// Call once read is over, before Flash_freeFlashFSM(). The buffer stays valid until the next flash operation.
unsigned int          getBiosBuffer(const unsigned char **const output);

// Write calls
FlashProgress         Flash_XBlastOSBankFlash(const unsigned char *inBuf, unsigned int size, unsigned int offset, bool overrideChecks);
FlashProgress         Flash_XBlastUserBankFlash(const unsigned char *inBuf, unsigned int size, unsigned int offset, FlashBank bank);
FlashProgress         Flash_SimpleBIOSBankFlash(const unsigned char *inBuf, unsigned int size, unsigned int offset);

// If Flash_eraseUserBank() accepts it. Never the bank of XBlast OS, or the TSOP: the console needs one to start.
bool                  Flash_canEraseBank(FlashBank bank);
// Same as a write call, but leaves the bank empty.
FlashProgress         Flash_eraseUserBank(FlashBank bank);

// To initiate read. Won't stall the system.
// To call once getting data from flash is done.

bool                  bootReadXBlastOSSettings(void);

FlashProgress         Flash_SaveXBlastOSSettings(void);

struct BiosIdentifier getBiosIdentifierFromFlash(void);

#ifdef DEV_FEATURES
unsigned int getBiosBufferSize(void);
unsigned int getStartingOffset(void);
unsigned int getCurrentAddr(void);
unsigned int getEraseSequenceMethod(void);
bool         getFirstEraseTry(void);
#endif

#endif /* FLASHDRIVER_H_ */
