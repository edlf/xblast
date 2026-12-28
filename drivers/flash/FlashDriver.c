// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * FlashDriver.c
 *
 *  Created on: Dec 5, 2016
 *      Author: cromwelldev
 */

#include "FlashDriver.h"
#include "FlashLowLevel.h"
#include "config.h"
#include "lib/cromwell/cromSystem.h"
#include "lib/misc/crc32.h"
#include "lpcmod_v1.h"
#include "md5.h"
#include "string.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/modchip/BootLPCMod.h"
#include "xblast/modchip/Xenium.h"
#include "xblast/modchip/XeniumBanks.h"
#include "xblast/modchip/xblastDebug.h"
#include "xblast/settings/xblastSettings.h"

// Constants
#define ImageSize256KB  (256 * 1024)
#define ImageSize512KB  (512 * 1024)
#define ImageSize1024KB (1024 * 1024)

#define FlashSectorSize_4KB (4 * 1024)
#define FlashBlockSize_64KB (64 * 1024)
#define FlashChipSize_256KB (256 * 1024)

#define EraseBusyCountMin 3

typedef enum {
    EraseSequenceMethod_Sector = 0U,
    EraseSequenceMethod_Block,
    EraseSequenceMethod_Chip
} EraseSequenceMethod;

// Variables
static uint8_t               biosBuffer[ImageSize1024KB];
static uint32_t              biosBufferSize;
static FlashBank             writtenBank; // By FlashTask_WriteBios
static bool                  isErasing;   // Same, but leaves it empty
static FlashOp               currentFlashOp;
static FlashErrorcodes       flashErrorCode;
static uint32_t              startingOffset;
static uint32_t              currentAddr;
static uint32_t              partSize; // One part is erased, written and verified before the next one
static uint32_t              currentPart;
static uint32_t              partStart, partEnd;
static bool                  isFinalCheck;
static FlashTask             currentFlashTask;
static EraseSequenceMethod   eraseSequenceMethod;
static uint32_t              eraseBusyCount;
static bool                  firstEraseTry;
static bool                  chipEraseAllowed;
static bool                  readSizeIsGuess; // Unknown flash device. Mirrored copies are removed once read.


static FlashErrorcodes       Flash_WriteBios(const uint8_t* buf, uint32_t size, uint32_t offset, FlashBank flashBank);
static bool                  startPart(uint32_t part);
static uint32_t              getBankSize(FlashBank flashBank);
static FlashErrorcodes       checkImageSize(uint32_t size, FlashBank flashBank);
static void                  mirrorimage(FlashBank flashBank);
static void                  removeMirroredCopies(void);
static FlashErrorcodes       validateOSImage(const uint8_t* inBuf, uint32_t size);
static void                  evaluateReadBackRange(void);
static struct BiosIdentifier getBiosIdentifierFromBuffer(const uint8_t* buf, uint32_t size);
static uint32_t              getXBlastOSSettingStartingOffset(struct BiosIdentifier biosID);
static uint32_t              calculateSettingsStructCRC32Value(const _LPCmodSettings* in);
static void                  injectSettingsInBuf(uint32_t offset);
static bool                  canWrite(uint8_t flashByte, uint8_t bufferByte);
static uint32_t              getEraseMethodSize(void);

void                         Flash_Init(void) {
    debugSPIPrint(DEBUG_FLASH_DRIVER, "init called.\n");
    FlashLowLevel_Init();

    Flash_freeFlashFSM();
}

// The Xbox boots from the start and the end of the flash. When a 256KB BIOS is repeated to fill 1MB, the copies in the
// middle aren't used. They go first, so the old BIOS still works if the power is cut or the chip fails by then.
// Returns false if there is no such part.
static bool startPart(uint32_t part) {
    const uint32_t count    = (biosBufferSize + partSize - 1) / partSize;
    uint32_t       position = part;

    if (part >= count) {
        return false;
    }
    if (part + 2 < count) {
        position = part + 1;
    } else if (part + 2 == count) {
        position = 0;
    }

    currentPart = part;
    partStart   = position * partSize;
    partEnd     = partStart + partSize < biosBufferSize ? partStart + partSize : biosBufferSize;
    currentAddr = partStart;
    return true;
}

// This also erases the parts that are already written, so start again with everything as a single part
static void switchToChipErase(void) {
    debugSPIPrint(DEBUG_FLASH_DRIVER, "Switching to chip erase.\n");
    eraseSequenceMethod = EraseSequenceMethod_Chip;
    partSize            = sizeof(biosBuffer);
    startPart(0);
}

void Flash_executeFlashFSM(void) {
    switch (currentFlashOp) {

    case FlashOp_Idle:

        break;
    case FlashOp_PendingOp:
        partSize = ImageSize256KB;
        if (currentFlashTask == FlashTask_WriteBios) {
            debugSPIPrint(DEBUG_FLASH_DRIVER, "Starting WriteBIOS sequence\n");
            startPart(0);
            currentFlashOp = FlashOp_EraseInProgress;
        } else if (currentFlashTask == FlashTask_ReadBios) {
            debugSPIPrint(DEBUG_FLASH_DRIVER, "Starting ReadBIOS sequence\n");
            currentFlashOp = FlashOp_ReadInProgress;
        } else if (currentFlashTask == FlashTask_WriteSettings) {
            debugSPIPrint(DEBUG_FLASH_DRIVER, "Starting WriteSettings sequence\n");
            currentFlashOp = FlashOp_ReadInProgress;
        } else if (currentFlashTask == FlashTask_ReadSettings) {
            debugSPIPrint(DEBUG_FLASH_DRIVER, "Starting ReadSettings sequence\n");
            currentFlashOp = FlashOp_ReadInProgress;
        }
        break;

    case FlashOp_EraseInProgress:
        if (FlashLowLevel_DeviceIsBusy()) {
            // This is good.
            eraseBusyCount++;
        } else {
            uint8_t byteFromFlash = FlashLowLevel_ReadByte(startingOffset + currentAddr);
            if (canWrite(byteFromFlash, biosBuffer[currentAddr])) // Byte does not require erase
            {
                currentAddr++; // Moving to next byte
                firstEraseTry  = true;
                eraseBusyCount = 0;

                if (currentAddr >= partEnd) // Erase is actually over
                {
                    debugSPIPrint(DEBUG_FLASH_DRIVER, "Desired range erased!   partStart=%u   partEnd=%u\n", partStart, partEnd);
                    // Nothing to write after a bank erase
                    currentFlashOp = (currentFlashTask == FlashTask_WriteBios && isErasing) ? FlashOp_VerifyInProgress : FlashOp_WriteInProgress;
                    currentAddr    = partStart;
                    return;
                }
            } else {
                debugSPIPrint(DEBUG_FLASH_DRIVER, "Require Erase on address: %u\n", startingOffset + currentAddr);
                if (firstEraseTry == false) // It't not the first time we got here for the same byte.
                {
                    debugSPIPrint(DEBUG_FLASH_DRIVER, "Second try for same address.\n");
                    if (eraseBusyCount < EraseBusyCountMin) {
                        firstEraseTry = true;
                        debugSPIPrint(DEBUG_FLASH_DRIVER, "Busy flag not set enough times.\n");
                        eraseBusyCount = 0;
                        // Erasing never happened. Command not supported? Moving to next possible command.
                        switch (eraseSequenceMethod) {
                        case EraseSequenceMethod_Sector:
                            if (flashDevice.flashType.m_support4KBErase & 1) {
                                eraseSequenceMethod = EraseSequenceMethod_Block;
                                debugSPIPrint(DEBUG_FLASH_DRIVER, "Switching to 64KB block erase.\n");
                            } else {
                                switchToChipErase();
                            }

                            if (currentFlashTask == FlashTask_WriteSettings) {
                                evaluateReadBackRange();
                                return;
                            }
                            break;
                        case EraseSequenceMethod_Block:
                            switchToChipErase();
                            if (currentFlashTask == FlashTask_WriteSettings) {
                                evaluateReadBackRange();
                                return;
                            }
                            break;
                        case EraseSequenceMethod_Chip:
                            currentFlashOp = FlashOp_Error;
                            flashErrorCode = FlashErrorcodes_FailedErase;
                            debugSPIPrint(DEBUG_FLASH_DRIVER, "Halt erase. No possible solution.\n");
                            return;
                        }
                    }
                }

                switch (eraseSequenceMethod) {
                case EraseSequenceMethod_Sector:
                    debugSPIPrint(DEBUG_FLASH_DRIVER, "Sector erase on address: %u\n", startingOffset + currentAddr);
                    FlashLowLevel_InititiateSectorErase(startingOffset + currentAddr);
                    break;
                case EraseSequenceMethod_Block:
                    debugSPIPrint(DEBUG_FLASH_DRIVER, "Block erase on address: %u\n", startingOffset + currentAddr);
                    FlashLowLevel_InititiateBlockErase(startingOffset + currentAddr);
                    break;
                case EraseSequenceMethod_Chip:
                    if (chipEraseAllowed == false) {
                        debugSPIPrint(DEBUG_FLASH_DRIVER, "Halt erase. Chip erase would wipe the other banks.\n");
                        currentFlashOp = FlashOp_Error;
                        flashErrorCode = FlashErrorcodes_FailedErase;
                        return;
                    }
                    debugSPIPrint(DEBUG_FLASH_DRIVER, "Chip erase\n");
                    FlashLowLevel_InititiateChipErase();
                    break;
                }
                firstEraseTry = false;
            }
        }
        break;

    case FlashOp_WriteInProgress:
        if (FlashLowLevel_DeviceIsBusy() == false) {
            if (currentAddr >= partEnd) {
                debugSPIPrint(DEBUG_FLASH_DRIVER, "Desired range wrote! Moving to Verify.\n");
                currentFlashOp = FlashOp_VerifyInProgress;
                currentAddr    = partStart;
            } else {
                uint8_t byteFromFlash = FlashLowLevel_ReadByte(startingOffset + currentAddr);
                if (byteFromFlash != biosBuffer[currentAddr]) {
                    FlashLowLevel_WriteByte(biosBuffer[currentAddr], startingOffset + currentAddr);
                }
                currentAddr++;
            }
        }
        break;

    case FlashOp_VerifyInProgress:
        if (FlashLowLevel_DeviceIsBusy() == false) {
            if (currentAddr >= partEnd) {
                if (startPart(currentPart + 1)) {
                    currentFlashOp = FlashOp_EraseInProgress;
                    return;
                }
                if (partEnd - partStart < biosBufferSize) {
                    // Everything once more, in case a part has changed another one
                    isFinalCheck = true;
                    partSize     = biosBufferSize;
                    startPart(0);
                    return;
                }
                debugSPIPrint(DEBUG_FLASH_DRIVER, "Verify completed.\n");
                if (isXenium() && currentFlashTask == FlashTask_WriteBios) {
                    XeniumBanks_setContent(writtenBank, isErasing == false);
                }
                currentFlashOp = FlashOp_Completed;
            } else {
                uint8_t byteFromFlash = FlashLowLevel_ReadByte(startingOffset + currentAddr);
                if (byteFromFlash == biosBuffer[currentAddr]) {
                    currentAddr++;
                } else {
                    debugSPIPrint(DEBUG_FLASH_DRIVER, "Data mismatch.   startingOffset=%u   currentAddr=%u   flash=%02X   buf=%02X\n", startingOffset, currentAddr, byteFromFlash, biosBuffer[currentAddr]);
                    currentFlashOp = FlashOp_Error;
                    flashErrorCode = FlashErrorcodes_FailedVerify;
                }
            }
        }
        break;

    case FlashOp_ReadInProgress:
        if (FlashLowLevel_DeviceIsBusy() == false) {
            biosBuffer[currentAddr] = FlashLowLevel_ReadByte(startingOffset + currentAddr);
            currentAddr++;

            if (currentAddr >= biosBufferSize) {
                currentAddr = 0;
                if (currentFlashTask == FlashTask_ReadBios) {
                    debugSPIPrint(DEBUG_FLASH_DRIVER, "Read BIOS completed.\n");
                    if (readSizeIsGuess) {
                        removeMirroredCopies();
                    }
                    currentFlashOp = FlashOp_Completed;
                } else if (currentFlashTask == FlashTask_ReadSettings) {
                    debugSPIPrint(DEBUG_FLASH_DRIVER, "Read Settings completed.\n");
                    currentFlashOp = FlashOp_Completed;
                } else if (currentFlashTask == FlashTask_WriteSettings) {
                    debugSPIPrint(DEBUG_FLASH_DRIVER, "Readback flash for context save.\n");
                    injectSettingsInBuf(getXBlastOSSettingStartingOffset(getBiosIdentifierFromFlash()));
                    startPart(0);
                    currentFlashOp = FlashOp_EraseInProgress;
                }
            }
        }
        break;

    case FlashOp_Completed:

        break;
    case FlashOp_Error:

        break;
    }
}

void Flash_freeFlashFSM(void) {
    debugSPIPrint(DEBUG_FLASH_DRIVER, "Reset flash FSM.\n");
    biosBufferSize   = 0;
    currentFlashOp   = FlashOp_Idle;
    flashErrorCode   = FlashErrorcodes_NoError;
    currentAddr      = 0;
    currentPart      = 0;
    partStart        = 0;
    isFinalCheck     = false;
    currentFlashTask = FlashTask_NoTask;
    switchOSBank(FlashBank_OSBank);
}

void Flash_forceUserAbort(void) {
    Flash_forceError(FlashErrorcodes_UserAbort);
}

void Flash_forceError(FlashErrorcodes errorCode) {
    currentFlashTask = FlashTask_WriteBios;
    currentFlashOp   = FlashOp_Error;
    flashErrorCode   = errorCode;
}

FlashProgress Flash_getProgress(void) {
    FlashProgress result;

    result.currentFlashOp   = currentFlashOp;
    result.currentFlashTask = currentFlashTask;
    result.flashErrorCode   = flashErrorCode;
    result.isFinalCheck     = isFinalCheck;
    if (biosBufferSize == 0) {
        result.progressInPercent = 0;
        result.verifiedInPercent = 0;
    } else {
        const uint32_t done      = currentPart * partSize + currentAddr - partStart; // The parts aren't done in order
        float          temp      = (float)(done + 1) / (float)biosBufferSize;
        result.progressInPercent = (uint8_t)(temp * 100);
        result.verifiedInPercent = currentPart * partSize * 100 / biosBufferSize;
    }

    return result;
}

uint32_t Flash_getPartCount(void) {
    return (biosBufferSize + ImageSize256KB - 1) / ImageSize256KB;
}

FlashProgress Flash_ReadDeviceInfo(const OBJECT_FLASH** const output) {
    FlashProgress result;

    result.currentFlashOp = FlashOp_Error;
    debugSPIPrint(DEBUG_FLASH_DRIVER, "Enter\n");

    if (currentFlashOp == FlashOp_Idle) {
        debugSPIPrint(DEBUG_FLASH_DRIVER, "Flash FSM idle.\n");
        if (FlashLowLevel_ReadDevice()) {
            result.currentFlashOp = FlashOp_Completed;
            debugSPIPrint(DEBUG_FLASH_DRIVER, "Device read.\n");
            *output                  = &flashDevice;
            result.flashErrorCode    = FlashErrorcodes_NoError;
            result.progressInPercent = 100;
            Flash_freeFlashFSM();

            return result;
        }
    }

    debugSPIPrint(DEBUG_FLASH_DRIVER, "Error! Flash FSM NOT idle.\n");

    result.flashErrorCode    = FlashErrorcodes_UnknownFlash;
    result.progressInPercent = 0;
    Flash_freeFlashFSM();

    return result;
}

FlashProgress Flash_ReadBIOSBank(FlashBank bank) {
    if (currentFlashOp == FlashOp_Idle) {
        debugSPIPrint(DEBUG_FLASH_DRIVER, "Flash FSM idle.\n");
        // A write protected device can't be identified, but it can be read.
        const bool isKnown   = FlashLowLevel_ReadDevice();
        const bool wholeChip = bank == FlashBank_FullTSOPBank || bank == FlashBank_NoBank;

        readSizeIsGuess      = wholeChip && isKnown == false;
        biosBufferSize       = readSizeIsGuess ? sizeof(biosBuffer) : getBankSize(bank);
        if (biosBufferSize > sizeof(biosBuffer)) {
            biosBufferSize = sizeof(biosBuffer);
        }
        startingOffset   = 0;
        currentFlashOp   = FlashOp_PendingOp;
        currentFlashTask = FlashTask_ReadBios;
    }

    return Flash_getProgress();
}

uint32_t getBiosBuffer(const uint8_t** const output) {
    *output = biosBuffer;
    return biosBufferSize;
}

FlashProgress Flash_XBlastOSBankFlash(const uint8_t* inBuf, uint32_t size, uint32_t offset, bool overrideChecks) {
    debugSPIPrint(DEBUG_FLASH_DRIVER, "Initiate XBlast OS update.\n");
    if (overrideChecks == false) {
        flashErrorCode = validateOSImage(inBuf, size);
    }
    if (flashErrorCode == FlashErrorcodes_NoError) {
        flashErrorCode = Flash_WriteBios(inBuf, size, offset, FlashBank_OSBank);
        if (flashErrorCode == FlashErrorcodes_NoError && areSettingsInFlash()) {
            // save settings in image to write
            // XXX: overrideChecks skips saving settings to image?
            injectSettingsInBuf(getXBlastOSSettingStartingOffset(getBiosIdentifierFromBuffer(biosBuffer, size)));
        }
    }
    if (flashErrorCode != FlashErrorcodes_NoError && currentFlashOp == FlashOp_Idle) {
        Flash_forceError(flashErrorCode);
    }

    return Flash_getProgress();
}

FlashProgress Flash_XBlastUserBankFlash(const uint8_t* inBuf, uint32_t size, uint32_t offset, FlashBank bank) {
    flashErrorCode = Flash_WriteBios(inBuf, size, offset, bank);
    if (flashErrorCode != FlashErrorcodes_NoError && currentFlashOp == FlashOp_Idle) {
        Flash_forceError(flashErrorCode);
    }

    return Flash_getProgress();
}

FlashProgress Flash_SimpleBIOSBankFlash(const uint8_t* inBuf, uint32_t size, uint32_t offset) {
    return Flash_XBlastUserBankFlash(inBuf, size, offset, FlashBank_NoBank);
}

bool Flash_canEraseBank(FlashBank bank) {
    if (isXenium()) {
        return getXeniumBank(bank) != NULL && Xenium_isUsedByOS(bank) == false;
    }
    return isXBlastOnLPC() && (bank == FlashBank_512Bank || bank == FlashBank_256Bank);
}

FlashProgress Flash_eraseUserBank(FlashBank bank) {
    if (Flash_canEraseBank(bank) == false) {
        Flash_forceError(FlashErrorcodes_WriteProtect);
        return Flash_getProgress();
    }
    return Flash_XBlastUserBankFlash(NULL, ImageSize256KB, 0, bank); // Repeated to fill the bank
}

static FlashProgress Flash_ReadXBlastOSSettingsRequest(void) {
    if (currentFlashOp == FlashOp_Idle) {
        debugSPIPrint(DEBUG_FLASH_DRIVER, "Flash FSM idle.\n");
        if (FlashLowLevel_ReadDevice() || isXecuter3()) // in an attempt to read settings when X3 flash protect is on.
        {
            currentFlashOp   = FlashOp_PendingOp;
            currentFlashTask = FlashTask_ReadSettings;

            switchOSBank(FlashBank_OSBank);
            biosBufferSize = sizeof(_LPCmodSettings);
            debugSPIPrint(DEBUG_FLASH_DRIVER, "Get settings offset.\n");
            startingOffset = getXBlastOSSettingStartingOffset(getBiosIdentifierFromFlash());

            debugSPIPrint(DEBUG_FLASH_DRIVER, "Size of Settings struct to read = %u\n", biosBufferSize);
            if (startingOffset == 0) {
                debugSPIPrint(DEBUG_FLASH_DRIVER, "Error! Could not locate proper save location.\n");
                currentFlashOp = FlashOp_Completed;
                *biosBuffer    = 0xff;
            }
        } else {
            currentFlashOp = FlashOp_Error;
        }
    }

    return Flash_getProgress();
}

static bool Flash_LoadXBlastOSSettings(_LPCmodSettings* input) {
    bool returnValue = false;
    if (currentFlashOp == FlashOp_Completed && currentFlashTask == FlashTask_ReadSettings) {
        const _LPCmodSettings* seeker = (const _LPCmodSettings*)biosBuffer;

        debugSPIPrint(DEBUG_FLASH_DRIVER, "Settings Version in Flash = %u   Expected:%u\n", seeker->settingsVersion, CurrentSettingsVersionNumber);
        if (seeker->settingsVersion == CurrentSettingsVersionNumber) {
            uint32_t calculatedCRC32 = calculateSettingsStructCRC32Value(seeker);
            debugSPIPrint(DEBUG_FLASH_DRIVER, "Calculated CRC32 : 0x%08X\n", calculatedCRC32);
            debugSPIPrint(DEBUG_FLASH_DRIVER, "Stored CRC32     : 0x%08X\n", seeker->crc32Value);

            if (calculatedCRC32 == seeker->crc32Value) {
                debugSPIPrint(DEBUG_FLASH_DRIVER, "Settings accepted in biosBuf. Size of buf = %u\n", biosBufferSize);
                memcpy(input, biosBuffer, sizeof(_LPCmodSettings));
                returnValue = true;
            }
        }
    }

    if (returnValue == false) {
        debugSPIPrint(DEBUG_FLASH_DRIVER, "Error? No settings in biosBuf...\n");
        populateSettingsStructWithDefault(input);
    }
    return returnValue;
}

bool bootReadXBlastOSSettings(void) {
    bool returnValue = true;
    debugSPIPrint(DEBUG_FLASH_DRIVER, "Initiate Read XBlast OS settings.\n");

    populateSettingsStructWithDefault(&LPCmodSettings);

    if (isXenium() && isXBE() == false && areSettingsInFlash() == false) {
        debugSPIPrint(DEBUG_FLASH_DRIVER, "Running from a Xenium user bank. Settings are read from the HDD later.\n");
        memcpy(&LPCmodSettingsOrigFromFlash, &LPCmodSettings, sizeof(_LPCmodSettings));
        return true;
    }

    if (returnValue) {
        FlashProgress progress = Flash_ReadXBlastOSSettingsRequest();

        while (cromwellLoop()) {
            progress = Flash_getProgress();

            if (progress.currentFlashOp == FlashOp_Completed || progress.currentFlashOp == FlashOp_Error) {
                debugSPIPrint(DEBUG_FLASH_DRIVER, "Read Settings from flash completed.\n");
                returnValue = Flash_LoadXBlastOSSettings(&LPCmodSettings);


                break;
            }

            Flash_executeFlashFSM();
        }
        validateBankSettings(&LPCmodSettings);
        memcpy(&LPCmodSettingsOrigFromFlash, &LPCmodSettings, sizeof(_LPCmodSettings));
    }

    Flash_freeFlashFSM();

    return returnValue;
}

FlashProgress Flash_SaveXBlastOSSettings(void) {
    if (currentFlashOp == FlashOp_Idle) {
        debugSPIPrint(DEBUG_FLASH_DRIVER, "Flash FSM idle.\n");
        currentFlashTask = FlashTask_WriteSettings; // Also needed to report the errors below.
        if (isXenium() && (areSettingsInFlash() == false || Xenium_canWrite(FlashBank_OSBank) == false)) {
            debugSPIPrint(DEBUG_FLASH_DRIVER, "No settings in this Xenium bank. Aborting.\n");
            currentFlashOp = FlashOp_Error;
            flashErrorCode = FlashErrorcodes_WriteProtect;
        } else if (FlashLowLevel_ReadDevice()) {
            startingOffset = getXBlastOSSettingStartingOffset(getBiosIdentifierFromFlash());

            if (startingOffset != 0) {
                eraseSequenceMethod = EraseSequenceMethod_Sector;
                eraseBusyCount      = 0;
                firstEraseTry       = true;
                chipEraseAllowed    = getBankSize(FlashBank_OSBank) == flashDevice.flashType.m_dwLengthInBytes; // Only this bank is restored
                biosBufferSize      = getEraseMethodSize();
                startingOffset &= ~(biosBufferSize - 1); // Whole blocks are erased, so read back from the start of this one

                currentFlashOp = FlashOp_PendingOp;

                debugSPIPrint(DEBUG_FLASH_DRIVER, "WriteSettings param set.\n");
            } else {
                debugSPIPrint(DEBUG_FLASH_DRIVER, "Flash does not contain XBlast OS image on selected bank. Aborting.\n");
                currentFlashOp = FlashOp_Error;
                flashErrorCode = FlashErrorcodes_FlashContentError;
            }
        } else {
            currentFlashOp = FlashOp_Error;
            flashErrorCode = FlashErrorcodes_UnknownFlash;
            if (isXecuter3()) {
                flashErrorCode = FlashErrorcodes_WriteProtect;
            }
        }
    }
    return Flash_getProgress();
}

static FlashErrorcodes Flash_WriteBios(const uint8_t* buf, uint32_t size, uint32_t offset, FlashBank flashBank) {
    if (currentFlashOp == FlashOp_Idle) {
        debugSPIPrint(DEBUG_FLASH_DRIVER, "Flash FSM idle.\n");
        if (isXenium() && Xenium_canWrite(flashBank) == false) {
            debugSPIPrint(DEBUG_FLASH_DRIVER, "Not one of our Xenium banks, or not selected. flashBank=%02X\n", flashBank);
            return FlashErrorcodes_WriteProtect;
        }
        if (FlashLowLevel_ReadDevice()) {
            flashErrorCode = checkImageSize(size, flashBank);

            if (flashErrorCode == FlashErrorcodes_NoError) {
                eraseSequenceMethod = EraseSequenceMethod_Sector;
                eraseBusyCount      = 0;
                firstEraseTry       = true;
                chipEraseAllowed    = getBankSize(flashBank) == flashDevice.flashType.m_dwLengthInBytes;

                currentFlashOp      = FlashOp_PendingOp;
                currentFlashTask    = FlashTask_WriteBios;

                biosBufferSize      = size;
                startingOffset      = offset;
                writtenBank         = flashBank;
                isErasing           = buf == NULL;
                if (isErasing) {
                    memset(biosBuffer, 0xFF, size);
                } else {
                    memcpy(biosBuffer, buf, size);
                }
                mirrorimage(flashBank);

                debugSPIPrint(DEBUG_FLASH_DRIVER, "WriteBIOS param set. flashBank=%02X    biosBufferSize=%u    startingOffset=%u.\n", flashBank, biosBufferSize, startingOffset);
            }
            return flashErrorCode;
        }
        debugSPIPrint(DEBUG_FLASH_DRIVER, "Error! No known flash device. Write protected?\n");
        return isXecuter3() ? FlashErrorcodes_WriteProtect : FlashErrorcodes_UnknownFlash;
    }
    debugSPIPrint(DEBUG_FLASH_DRIVER, "Error! Flash FSM **NOT** idle.\n");

    return FlashErrorcodes_UndefinedError;
}

// Compare what is currently mapped at offset with the first 512KB of biosBuffer
static bool sameAsBiosBuffer(uint32_t offset) {
    for (uint32_t i = 0; i < ImageSize512KB; i++) {
        if (FlashLowLevel_ReadByte(offset + i) != biosBuffer[i]) {
            return false;
        }
    }

    return true;
}

FlashErrorcodes Flash_checkTSOPBanks(FlashBank target, bool* verified) {
    bool sameAsBank0, sameAsBank1, isDriven;

    *verified = false;

    if (currentFlashOp != FlashOp_Idle || (target != FlashBank_SplitTSOP0Bank && target != FlashBank_SplitTSOP1Bank)) {
        return FlashErrorcodes_BankSwitchFailed;
    }
    if (FlashLowLevel_ReadDevice() == false) {
        return FlashErrorcodes_UnknownFlash;
    }
    if (flashDevice.flashType.m_dwLengthInBytes != ImageSize1024KB) {
        return FlashErrorcodes_BankSwitchFailed;
    }

    // Remember what is visible now, then look at both banks.
    LPCMod_ReadIO(NULL);
    isDriven = GenPurposeIOs.A19BufEn;
    for (uint32_t i = 0; i < ImageSize512KB; i++) {
        biosBuffer[i] = FlashLowLevel_ReadByte(i);
    }
    driveTSOPBank(FlashBank_SplitTSOP0Bank);
    sameAsBank0 = sameAsBiosBuffer(0);
    driveTSOPBank(FlashBank_SplitTSOP1Bank);
    sameAsBank1 = sameAsBiosBuffer(0);

    if (isDriven == false) {
        setTSOPBootBank(FlashBank_FullTSOPBank); // Leave the A19 line alone once done
    } else if (sameAsBank0 && sameAsBank1) {
        // Any of the two is fine now. After flashing, the other bank is the one that still has what we booted from.
        setTSOPBootBank(target == FlashBank_SplitTSOP0Bank ? FlashBank_SplitTSOP1Bank : FlashBank_SplitTSOP0Bank);
    } else {
        setTSOPBootBank(sameAsBank1 ? FlashBank_SplitTSOP1Bank : FlashBank_SplitTSOP0Bank);
    }
    switchOSBank(FlashBank_OSBank);

    debugSPIPrint(DEBUG_FLASH_DRIVER, "TSOP banks. driven=%u  same as bank0=%u  bank1=%u\n", isDriven, sameAsBank0, sameAsBank1);

    if (sameAsBank0 == false && sameAsBank1 == false) {
        return FlashErrorcodes_BankSwitchFailed;
    }
    if (sameAsBank0 && sameAsBank1) {
        // Same content in both banks, or the A19 line doesn't follow. It surely doesn't if the upper half of the chip is different.
        return sameAsBiosBuffer(ImageSize512KB) ? FlashErrorcodes_NoError : FlashErrorcodes_BankSwitchFailed;
    }

    *verified = true;
    return FlashErrorcodes_NoError;
}

static FlashErrorcodes checkImageSize(uint32_t size, FlashBank flashBank) {
    const uint32_t  targetSize  = getBankSize(flashBank);
    FlashErrorcodes returnValue = FlashErrorcodes_FileSizeError;

    if (size > 0 && size <= targetSize && targetSize <= sizeof(biosBuffer) &&
        targetSize <= flashDevice.flashType.m_dwLengthInBytes) {
        // The image is mirrored by doubling it until the bank is full. It has to fit exactly.
        if (size % ImageSize256KB == 0 && targetSize % size == 0) {
            returnValue = FlashErrorcodes_NoError;
        }
    }

    return returnValue;
}

static uint32_t getBankSize(FlashBank flashBank) {
    uint32_t targetSize = ImageSize256KB;

    if (isXenium()) {
        targetSize = Xenium_getBankSize(flashBank);
        return targetSize != 0 ? targetSize : flashDevice.flashType.m_dwLengthInBytes;
    }

    switch (flashBank) {

    case FlashBank_OSBank:
    case FlashBank_256Bank:
        // Already properly set
        break;

    case FlashBank_512Bank:
    case FlashBank_SplitTSOP0Bank:
    case FlashBank_SplitTSOP1Bank:
        targetSize = ImageSize512KB;
        break;

    case FlashBank_FullTSOPBank:
    case FlashBank_NoBank:
    default:
        targetSize = flashDevice.flashType.m_dwLengthInBytes;
        break;
    }

    return targetSize;
}

static void mirrorimage(FlashBank flashBank) {
    const uint32_t targetSize = getBankSize(flashBank);

    while (biosBufferSize < targetSize) {
        memcpy(biosBuffer + biosBufferSize, biosBuffer, biosBufferSize);
        biosBufferSize += biosBufferSize;
        debugSPIPrint(DEBUG_FLASH_DRIVER, "Mirroring image to fill size. NewSize=%u\n", biosBufferSize);
    }
}

// A small chip shows up several times in the 1MB that was read. Only keep what is unique.
static void removeMirroredCopies(void) {
    while (biosBufferSize > ImageSize256KB && memcmp(biosBuffer, biosBuffer + biosBufferSize / 2, biosBufferSize / 2) == 0) {
        biosBufferSize /= 2;
    }
}

static FlashErrorcodes validateOSImage(const uint8_t* inBuf, uint32_t size) {
    uint32_t        md5Size;
    uint8_t         md5result[16];
    MD5_CTX         hashcontext;
    int             i;
    FlashErrorcodes exitCode = FlashErrorcodes_NoError;
    debugSPIPrint(DEBUG_FLASH_DRIVER, "Validating XBlast OS image in various ways.\n");

    if (size != ImageSize256KB) {
        debugSPIPrint(DEBUG_FLASH_DRIVER, "Incorrect image file size. Aborting.\n");
        return FlashErrorcodes_FileSizeError;
    }

    const struct BiosIdentifier* biosID = (const struct BiosIdentifier*)(inBuf + size - sizeof(struct BiosIdentifier));

    if (strncmp(biosID->Name, PROG_NAME, strlen(PROG_NAME))) {
        debugSPIPrint(DEBUG_FLASH_DRIVER, "Detected device not XBlast Mod compatible. Aborting.\n");
        return FlashErrorcodes_InvalidUpdateFile;
    }

    debugSPIPrint(DEBUG_FLASH_DRIVER, "BiosIdentifier Header v%u.\n", biosID->HeaderVersion);
    if (biosID->HeaderVersion == HeaderVersionV2) {
        md5Size = biosID->BiosSize;
    } else if (biosID->HeaderVersion == HeaderVersionV1) {
        md5Size  = ImageSize256KB - FlashSectorSize_4KB;
        exitCode = FlashErrorcodes_DowngradeWarning;
    } else {
        debugSPIPrint(DEBUG_FLASH_DRIVER, "Invalid BiosIdentifier Header version. Aborting.\n");
        return FlashErrorcodes_InvalidUpdateFile;
    }

    MD5_Init(&hashcontext);
    debugSPIPrint(DEBUG_FLASH_DRIVER, "Calculating md5 hash on buffer size %u.\n", md5Size);
    MD5_Update(&hashcontext, inBuf, md5Size);
    MD5_Final(md5result, &hashcontext);
    for (i = 0; i < 16; i++) {
        if (md5result[i] != biosID->MD5Hash[i]) {
            debugSPIPrint(DEBUG_FLASH_DRIVER, "MD5 value mismatch!\n");
            exitCode = FlashErrorcodes_MD5Mismatch;
            break;
        }
    }

    debugSPIPrint(DEBUG_FLASH_DRIVER, "XBlast OS image appears to be valid.\n");

    return exitCode;
}

static void evaluateReadBackRange(void) {
    debugSPIPrint(DEBUG_FLASH_DRIVER, "Re-evaluating readback range.\n");
    // Previous read back data is obviously not covering the new range we're about to erase.
    startingOffset &= ~(getEraseMethodSize() - 1);
    biosBufferSize = getEraseMethodSize();
    currentAddr    = 0;
    currentFlashOp = FlashOp_ReadInProgress;
    debugSPIPrint(DEBUG_FLASH_DRIVER, "startingOffset=0x%X    erase size=%u\n", startingOffset, biosBufferSize);
}

struct BiosIdentifier getBiosIdentifierFromFlash(void) {
    struct BiosIdentifier out;
    uint8_t*              ptr = (uint8_t*)&out;
    memset(ptr, 0xFF, sizeof(struct BiosIdentifier));
    uint32_t i;

    debugSPIPrint(DEBUG_FLASH_DRIVER, "Reading BIOS Identifier from flash.\n");
    for (i = 0; i < sizeof(struct BiosIdentifier); i++) {
        ptr[i] = FlashLowLevel_ReadByte(ImageSize256KB - sizeof(struct BiosIdentifier) + i);
    }

    debugSPIPrint(DEBUG_FLASH_DRIVER, "Complete.\n");
    return out;
}

static struct BiosIdentifier getBiosIdentifierFromBuffer(const uint8_t* buf, uint32_t size) {
    struct BiosIdentifier  out;
    struct BiosIdentifier* seeker;
    uint8_t*               ptr = (uint8_t*)&out;
    memset(ptr, 0xFF, sizeof(struct BiosIdentifier));

    if (size == ImageSize256KB) {
        seeker = (struct BiosIdentifier*)(buf + size - sizeof(struct BiosIdentifier));
        if (memcmp(seeker->Name, PROG_NAME, strlen(PROG_NAME)) == 0) {
            memcpy(&out, seeker, sizeof(struct BiosIdentifier));
        }
    }

    return out;
}

static uint32_t getXBlastOSSettingStartingOffset(struct BiosIdentifier biosID) {
    uint32_t settingsOffset = 0;
    char     temp[33];

    memcpy(temp, biosID.Magic, 4);
    temp[4] = '\0';
    debugSPIPrint(DEBUG_FLASH_DRIVER, "BiosIdentifier content\n");
    debugSPIPrint(DEBUG_FLASH_DRIVER, "Magic:          %s\n", temp);
    debugSPIPrint(DEBUG_FLASH_DRIVER, "HeaderVersion:  %u\n", biosID.HeaderVersion);
    debugSPIPrint(DEBUG_FLASH_DRIVER, "XboxVersion:    %u\n", biosID.XboxVersion);
    debugSPIPrint(DEBUG_FLASH_DRIVER, "VideoEncoder:   %u\n", biosID.VideoEncoder);
    debugSPIPrint(DEBUG_FLASH_DRIVER, "Option1:        %u\n", biosID.Option1);
    debugSPIPrint(DEBUG_FLASH_DRIVER, "Option2:        %u\n", biosID.Option2);
    debugSPIPrint(DEBUG_FLASH_DRIVER, "Option3:        %u\n", biosID.Option3);
    debugSPIPrint(DEBUG_FLASH_DRIVER, "BiosSize:       %u\n", biosID.BiosSize);
    memcpy(temp, biosID.Name, 32);
    temp[32] = '\0';
    debugSPIPrint(DEBUG_FLASH_DRIVER, "Name:           %s\n", biosID.Name);
    debugSPIPrint(DEBUG_FLASH_DRIVER, "MD5Hash:        %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X\n", biosID.MD5Hash[0], biosID.MD5Hash[1], biosID.MD5Hash[2], biosID.MD5Hash[3], biosID.MD5Hash[4], biosID.MD5Hash[5], biosID.MD5Hash[6], biosID.MD5Hash[7], biosID.MD5Hash[8], biosID.MD5Hash[9], biosID.MD5Hash[10], biosID.MD5Hash[11], biosID.MD5Hash[12], biosID.MD5Hash[13], biosID.MD5Hash[14], biosID.MD5Hash[15]);

    // Settings location is calculated the same way for both HeaderVersion 1 and 2
    if (biosID.HeaderVersion == HeaderVersionV2 || biosID.HeaderVersion == HeaderVersionV1) {
        if (memcmp(biosID.Name, PROG_NAME, strlen(PROG_NAME)) == 0) {
            if (biosID.Option1 & Option1_SaveSettingsLocationBit) {
                settingsOffset = biosID.BiosSize;

                // No proper offset in BiosID? No setting save!
                if (settingsOffset >= ImageSize256KB) {
                    settingsOffset = 0;
                }
                // Never go below the 192KB mark
                // This is to make sure we're always positioned inside the last 64KB sector for Sector based flash devices.
                else if (settingsOffset < (3 * FlashBlockSize_64KB)) {
                    settingsOffset = 3 * FlashBlockSize_64KB;
                } else {
                    // Next 4KB sector after the BIOS. No setting save if there is no room left before the BiosIdentifier.
                    settingsOffset = (settingsOffset + FlashSectorSize_4KB - 1) & ~((uint32_t)FlashSectorSize_4KB - 1);
                    if (settingsOffset + sizeof(_LPCmodSettings) > ImageSize256KB - sizeof(struct BiosIdentifier)) {
                        settingsOffset = 0;
                    }
                }
            }
        }
    }
    // TODO: Put else statement for BiosHeader migration from previous to current version.

    debugSPIPrint(DEBUG_FLASH_DRIVER, "XBlast OS settings starting offset is %u\n", settingsOffset);

    return settingsOffset;
}

static uint32_t calculateSettingsStructCRC32Value(const _LPCmodSettings* in) {
    uint32_t returnValue = crc32buf((uint8_t*)in, sizeof(_LPCmodSettings) - sizeof(_CRC32SettingsValue));

    return returnValue;
}

static void injectSettingsInBuf(uint32_t offset) {
    // Adding Settings data to write buffer.
    if (offset != 0) {
        LPCmodSettings.crc32Value = calculateSettingsStructCRC32Value(&LPCmodSettings);
        debugSPIPrint(DEBUG_FLASH_DRIVER, "Calculated Settings CRC32 value to write : 0x%08X\n", LPCmodSettings.crc32Value);
        debugSPIPrint(DEBUG_FLASH_DRIVER, "Copying settings data (%u bytes) at offset %u in biosBuffer\n", sizeof(_LPCmodSettings), (offset % biosBufferSize));

        memcpy(biosBuffer + (offset % biosBufferSize), (const void*)&LPCmodSettings, sizeof(_LPCmodSettings));
    }
}

static bool canWrite(uint8_t flashByte, uint8_t bufferByte) {
    uint8_t result = (~flashByte) & bufferByte;
    if (result != 0) {
        return false;
    }

    return true;
}

static uint32_t getEraseMethodSize(void) {
    if (flashDevice.flashType.m_support4KBErase & 1) {
        switch (eraseSequenceMethod) {
        case EraseSequenceMethod_Sector:
            return FlashSectorSize_4KB;
        case EraseSequenceMethod_Block:
            return FlashBlockSize_64KB;
        case EraseSequenceMethod_Chip:
            return FlashChipSize_256KB;
        }
    } else {
        switch (eraseSequenceMethod) {
        case EraseSequenceMethod_Sector:
        case EraseSequenceMethod_Block:
            return FlashBlockSize_64KB;
        case EraseSequenceMethod_Chip:
            return FlashChipSize_256KB;
        }
    }

    return FlashChipSize_256KB;
}

#ifdef DEV_FEATURES
uint32_t getBiosBufferSize(void) { return biosBufferSize; }
uint32_t getStartingOffset(void) { return startingOffset; }
uint32_t getCurrentAddr(void) { return currentAddr; }
uint32_t getEraseSequenceMethod(void) { return eraseSequenceMethod; }
bool     getFirstEraseTry(void) { return firstEraseTry; }
#endif
