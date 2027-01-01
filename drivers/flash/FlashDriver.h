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
#include "ModchipRegisters.h"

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
void                  Flash_doNextStep(void);

// Call once the job is over, also if it failed
void                  Flash_finish(void);

void                  Flash_cancel(void);

// Put a write job in error, for the UI to report it
void                  Flash_setError(FlashErrorcodes errorCode);

// Check that the split TSOP banks can be selected. To call before flashing one of them.
// verified is false when both banks have the same content, there is no way to tell in that case.
FlashErrorcodes       Flash_checkTSOPBanks(FlashBank target, bool* verified);

FlashProgress         Flash_getProgress(void);

// How many parts a write job has. Each one is as big as the image, or 256KB when erasing.
uint32_t              Flash_getPartCount(void);
uint32_t              Flash_getPartSize(void);

// Fills flashDevice. Returns false if no known chip is found, or during a job.
bool                  Flash_ReadDeviceInfo(void);

// How much of the bank can be read or written. Without banks it's the first MB at most, even if the chip is bigger, like the
// one of a Xecuter 3. The chip must be identified first.
uint32_t              Flash_getBankSize(FlashBank bank);

// Starts a job that reads the bank, that must already be selected
FlashProgress         Flash_startReading(FlashBank bank);
// Call once read is over, before Flash_finish(). The buffer stays valid until the next flash operation.
uint32_t              getBiosBuffer(const uint8_t** const output);

// These start a write job. An image that's too small for its bank gets repeated.
// XBlast OS goes to its own bank (FlashBank_OSBank), or the main or recovery bank of a Xenium or a Modxo. Keeps the settings, but
// never stores them in the recovery bank.
FlashProgress         Flash_startWritingOS(const uint8_t* image, uint32_t size, FlashBank bank, bool skipChecks);
FlashProgress         Flash_startWritingUserBank(const uint8_t* image, uint32_t size, FlashBank bank);
FlashProgress         Flash_startWritingChip(const uint8_t* image, uint32_t size); // The whole chip

// Same, but leaves the bank empty. Only if canEraseBank() is true.
FlashProgress         Flash_startErasing(FlashBank bank);

// Into xblastSettings. Returns false if there are none, it has the default ones then.
bool                  bootReadXBlastOSSettings(void);

// The modchip in these settings, from the bank that's readable when the console starts. ModchipChoice_Auto if there are none.
// Works before the modchip and the flash chip are known.
uint8_t               Flash_readModchipChoice(void);

FlashProgress         Flash_startSavingSettings(void);

struct BiosIdentifier getBiosIdentifierFromFlash(void);

#ifdef DEV_FEATURES
uint32_t getBiosBufferSize(void);
uint32_t getStartingOffset(void);
uint32_t getCurrentAddr(void);
uint32_t getEraseSequenceMethod(void);
uint32_t getEraseTries(void);
#endif

#endif /* FLASHDRIVER_H_ */
