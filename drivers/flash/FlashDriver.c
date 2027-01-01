// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * FlashDriver.c
 *
 *  Created on: Dec 5, 2016
 *      Author: cromwelldev
 */

#include "FlashDriver.h"
#include "FlashLowLevel.h"
#include "ModchipRegisters.h"
#include "OSImage.h"
#include "lib/misc/crc32.h"
#include "lib/time/timeManagement.h"
#include "string.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/modchip/ModchipBanks.h"
#include "xblast/modchip/ModchipControl.h"
#include "xblast/modchip/Xenium.h"
#include "xblast/modchip/xblastDebug.h"
#include "xblast/settings/xblastSettings.h"

// A job goes through these, one byte for each call of Flash_doNextStep():
//   Write a BIOS:   erase, write and verify each part, then verify everything once more
//   Erase a bank:   same, but there is nothing to write
//   Read a BIOS:    read
//   Write settings: read the block they are in, change them, then erase, write and verify this block

#define KB 1024

#define SECTOR_SIZE (4 * KB)

// In the recovery bank of a Xenium, see keepRecoveryData()
#define RECOVERY_DATA_START (224 * KB)
#define RECOVERY_DATA_BLOCK 512

// An erase makes the chip busy for longer than this many reads. If it doesn't, the chip has ignored the command.
#define ERASE_BUSY_COUNT_MIN 3

// How often the same byte is erased, before the chip is considered to be broken
#define ERASE_TRIES 5

// In ms. An erase can take 15 seconds, and longer for the whole chip. When it fails, some chips stay busy until they
// are reset.
#define BUSY_TIME_LIMIT       (30 * 1000)
#define CHIP_ERASE_TIME_LIMIT (120 * 1000)

typedef enum {
    ERASE_SECTOR,
    ERASE_BLOCK,
    ERASE_CHIP
} EraseMethod;

// The job
static FlashTask       currentFlashTask;
static FlashOp         currentFlashOp;
static FlashErrorcodes flashErrorCode;
static uint8_t         biosBuffer[1024 * KB]; // What gets written, or what was read
static uint32_t        biosBufferSize;
static uint32_t        bufferStart;     // Where biosBuffer is in the flash
static FlashBank       writtenBank;     // By FlashTask_WriteBios
static bool            isErasing;       // Same, but leaves it empty
static bool            readSizeIsGuess; // Unknown flash device. Mirrored copies are removed once read.

// How far it is
static uint32_t        imageSize = 256 * KB; // Of the BIOS. When it's repeated, each copy is a part.
static uint32_t        partSize;             // One part is erased, written and verified before the next one
static uint32_t        currentPart;
static uint32_t        partStart, partEnd; // In biosBuffer
static uint32_t        position;           // Same, the next byte
static bool            isFinalCheck;
static bool            isWaiting; // For the chip, since waitStart
static uint32_t        waitStart;

// Erasing
static EraseMethod     eraseMethod;
static bool            chipEraseAllowed;
static uint32_t        eraseTries; // Of the byte at position
static uint32_t        eraseBusyCount;

void                   Flash_Init(void) {
    debugSPIPrint(DEBUG_FLASH_DRIVER, "init called.\n");
    FlashLowLevel_Init();
    Flash_finish();
}

uint32_t Flash_getBankSize(FlashBank bank) {
    const uint32_t size = getModchipBankSize(bank);

    if (size != 0) {
        return size;
    }
    return flashDevice.type.size < sizeof(biosBuffer) ? flashDevice.type.size : sizeof(biosBuffer);
}

// Settings

struct BiosIdentifier getBiosIdentifierFromFlash(void) {
    struct BiosIdentifier id;
    uint8_t*              bytes = (uint8_t*)&id;

    for (uint32_t i = 0; i < sizeof(id); i++) {
        bytes[i] = FlashLowLevel_ReadByte(OS_IMAGE_SIZE - sizeof(id) + i);
    }
    return id;
}

// 0 if the selected bank has none
static uint32_t getSettingsOffsetInFlash(void) {
    const struct BiosIdentifier id = getBiosIdentifierFromFlash();

    return OSImage_getSettingsOffset(&id);
}

static uint32_t getSettingsCRC32(const XBlastSettings* settings) {
    return crc32buf((const uint8_t*)settings, sizeof(XBlastSettings) - sizeof(_CRC32SettingsValue));
}

// offset is in the bank. biosBuffer can have only a part of it.
static void putSettingsInBuffer(uint32_t offset, XBlastSettings* settings) {
    if (offset == 0) {
        return;
    }
    settings->crc32Value = getSettingsCRC32(settings);
    memcpy(biosBuffer + offset % biosBufferSize, settings, sizeof(XBlastSettings));
}

// Of the selected bank
static bool readBankSettings(XBlastSettings* settings) {
    const uint32_t offset = getSettingsOffsetInFlash();
    XBlastSettings read;
    uint8_t*       bytes = (uint8_t*)&read;

    if (offset == 0) {
        return false;
    }
    for (uint32_t i = 0; i < sizeof(read); i++) {
        bytes[i] = FlashLowLevel_ReadByte(offset + i);
    }

    debugSPIPrint(DEBUG_FLASH_DRIVER, "Settings at %u: version=%u  expected=%u  crc32=0x%08X\n", offset, read.settingsVersion, CurrentSettingsVersionNumber, read.crc32Value);
    if (read.settingsVersion != CurrentSettingsVersionNumber || read.crc32Value != getSettingsCRC32(&read)) {
        return false;
    }
    memcpy(settings, &read, sizeof(read));
    return true;
}

static bool readSettings(XBlastSettings* settings) {
    // When its write protection is on, the chip of a Xecuter 3 can be read but not identified
    if (FlashLowLevel_ReadDevice() == false && isXecuter3() == false) {
        return false;
    }
    switchOSBank(FlashBank_OSBank);
    return readBankSettings(settings);
}

bool bootReadXBlastOSSettings(void) {
    bool isRead;

    populateSettingsStructWithDefault(&xblastSettings);
    xblastSettings.OSsettings.modchip = getTriedModchipChoice(); // Was found in flash, even if the rest can't be used

    if (isXBE() == false && areSettingsInFlash() == false) {
        debugSPIPrint(DEBUG_FLASH_DRIVER, "No settings in this bank. They are read from the HDD later.\n");
        memcpy(&savedSettings, &xblastSettings, sizeof(XBlastSettings));
        return true;
    }

    isRead = readSettings(&xblastSettings);
    validateSettings(&xblastSettings);
    memcpy(&savedSettings, &xblastSettings, sizeof(XBlastSettings));
    Flash_finish();
    return isRead;
}

uint8_t Flash_readModchipChoice(void) {
    static XBlastSettings settings; // Too big for the stack

    if (readBankSettings(&settings) == false || settings.OSsettings.modchip >= ModchipChoice_COUNT) {
        return ModchipChoice_Auto;
    }
    return settings.OSsettings.modchip;
}

// The steps of a job

static void setError(FlashErrorcodes errorCode) {
    currentFlashOp = FlashOp_Error;
    flashErrorCode = errorCode;
}

// The Xbox boots from the start and the end of the flash. When a 256KB BIOS is repeated to fill 1MB, the copies in the
// middle aren't used. They go first, so the old BIOS still works if the power is cut or the chip fails by then.
// Returns false if there is no such part.
static bool startPart(uint32_t part) {
    const uint32_t count = (biosBufferSize + partSize - 1) / partSize;
    uint32_t       place = part;

    if (part >= count) {
        return false;
    }
    if (part + 2 < count) {
        place = part + 1;
    } else if (part + 2 == count) {
        place = 0;
    }

    currentPart = part;
    partStart   = place * partSize;
    partEnd     = partStart + partSize < biosBufferSize ? partStart + partSize : biosBufferSize;
    position    = partStart;
    return true;
}

// If the chip takes too long, the job is in error and this also returns true.
static bool isBusy(FlashErrorcodes errorCode) {
    const uint32_t limit = eraseMethod == ERASE_CHIP ? CHIP_ERASE_TIME_LIMIT : BUSY_TIME_LIMIT;

    if (FlashLowLevel_DeviceIsBusy() == false) {
        isWaiting = false;
        return false;
    }

    if (isWaiting == false) {
        isWaiting = true;
        waitStart = getMS();
    } else if (getElapsedTimeSince(waitStart) > limit) {
        debugSPIPrint(DEBUG_FLASH_DRIVER, "Still busy at address %u. Giving up.\n", bufferStart + position);
        FlashLowLevel_Reset();
        setError(errorCode);
    }
    return true;
}

static void start(void) {
    partSize  = sizeof(biosBuffer); // Settings are in a single part
    isWaiting = false;              // An aborted job can leave it on
    if (currentFlashTask == FlashTask_WriteBios) {
        partSize = imageSize;
        startPart(0);
        currentFlashOp = FlashOp_EraseInProgress;
    } else {
        currentFlashOp = FlashOp_ReadInProgress;
    }
}

// Writing can only clear bits
static bool mustErase(uint8_t flashByte, uint8_t newByte) {
    return (newByte & ~flashByte) != 0;
}

// How much is erased at once. For settings, that much is read back and written again.
static uint32_t getEraseSize(void) {
    if (eraseMethod == ERASE_CHIP) {
        return 256 * KB; // Only allowed when the bank of XBlast OS is the whole chip
    }
    if (flashDevice.type.kind == FLASH_MODXO || (eraseMethod == ERASE_SECTOR && flashDevice.type.kind == FLASH_29XXX_4KB)) {
        return SECTOR_SIZE;
    }
    return 64 * KB;
}

// The chip has ignored the current method. Returns false if there is no other one.
static bool switchEraseMethod(void) {
    if (eraseMethod == ERASE_CHIP) {
        debugSPIPrint(DEBUG_FLASH_DRIVER, "Halt erase. No possible solution.\n");
        return false;
    }

    if (eraseMethod == ERASE_SECTOR && flashDevice.type.kind == FLASH_29XXX_4KB) {
        debugSPIPrint(DEBUG_FLASH_DRIVER, "Switching to 64KB block erase.\n");
        eraseMethod = ERASE_BLOCK;
    } else {
        // This also erases the parts that are already written, so start again with everything as a single part
        debugSPIPrint(DEBUG_FLASH_DRIVER, "Switching to chip erase.\n");
        eraseMethod = ERASE_CHIP;
        partSize    = sizeof(biosBuffer);
        startPart(0);
    }
    return true;
}

// More than before gets erased with the settings, so more has to be read back first
static void readBackAgain(void) {
    biosBufferSize = getEraseSize();
    bufferStart &= ~(biosBufferSize - 1);
    position       = 0;
    currentFlashOp = FlashOp_ReadInProgress;
}

// At position
static void startErase(void) {
    const uint32_t address = bufferStart + position;

    debugSPIPrint(DEBUG_FLASH_DRIVER, "Erase method %u at address %u\n", eraseMethod, address);
    if (eraseMethod == ERASE_SECTOR) {
        FlashLowLevel_EraseSector(address);
    } else if (eraseMethod == ERASE_BLOCK) {
        FlashLowLevel_EraseBlock(address);
    } else if (chipEraseAllowed) {
        FlashLowLevel_EraseChip();
    } else {
        debugSPIPrint(DEBUG_FLASH_DRIVER, "Halt erase. Chip erase would wipe the other banks.\n");
        setError(FlashErrorcodes_FailedErase);
        return;
    }
    eraseTries++;
}

// Looks for the next byte that can't be written, and erases there
static void eraseStep(void) {
    if (isBusy(FlashErrorcodes_FailedErase)) {
        eraseBusyCount++;
        return;
    }

    if (mustErase(FlashLowLevel_ReadByte(bufferStart + position), biosBuffer[position]) == false) {
        position++;
        eraseTries     = 0;
        eraseBusyCount = 0;
        if (position >= partEnd) {
            const bool isEmpty = currentFlashTask == FlashTask_WriteBios && isErasing;

            currentFlashOp     = isEmpty ? FlashOp_VerifyInProgress : FlashOp_WriteInProgress;
            position           = partStart;
        }
        return;
    }

    if (eraseTries > 0 && eraseBusyCount < ERASE_BUSY_COUNT_MIN && flashDevice.type.kind != FLASH_MODXO) { // It has no other method
        eraseTries     = 0;
        eraseBusyCount = 0;
        if (switchEraseMethod() == false) {
            setError(FlashErrorcodes_FailedErase);
            return;
        }
        if (currentFlashTask == FlashTask_WriteSettings) {
            readBackAgain();
            return;
        }
    }
    if (eraseTries >= ERASE_TRIES) {
        debugSPIPrint(DEBUG_FLASH_DRIVER, "Halt erase. Address %u can't be erased.\n", bufferStart + position);
        setError(FlashErrorcodes_FailedErase);
        return;
    }
    startErase();
}

// Skipped if it's already right. position is always at the start of a sector here.
static void writeSector(void) {
    for (uint32_t i = 0; i < SECTOR_SIZE; i++) {
        if (FlashLowLevel_ReadByte(bufferStart + position + i) != biosBuffer[position + i]) {
            FlashLowLevel_WriteSector(bufferStart + position, &biosBuffer[position]);
            break;
        }
    }
    position += SECTOR_SIZE;
}

static void writeStep(void) {
    if (isBusy(FlashErrorcodes_FailedProgram)) {
        return;
    }
    if (position >= partEnd) {
        currentFlashOp = FlashOp_VerifyInProgress;
        position       = partStart;
        return;
    }

    if (flashDevice.type.kind == FLASH_MODXO) {
        writeSector();
        return;
    }
    if (FlashLowLevel_ReadByte(bufferStart + position) != biosBuffer[position]) {
        FlashLowLevel_WriteByte(bufferStart + position, biosBuffer[position]);
    }
    position++;
}

static void endPart(void) {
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
    if (currentFlashTask == FlashTask_WriteBios) {
        updateBankList(writtenBank, isErasing == false);
    }
    currentFlashOp = FlashOp_Completed;
}

static void verifyStep(void) {
    if (isBusy(FlashErrorcodes_FailedProgram)) {
        return;
    }
    if (position >= partEnd) {
        endPart();
        return;
    }

    if (FlashLowLevel_ReadByte(bufferStart + position) != biosBuffer[position]) {
        debugSPIPrint(DEBUG_FLASH_DRIVER, "Data mismatch at address %u. Expected %02X\n", bufferStart + position, biosBuffer[position]);
        setError(FlashErrorcodes_FailedVerify);
        return;
    }
    position++;
}

// A small chip shows up several times in the 1MB that was read. Only keep what is unique.
static void removeMirroredCopies(void) {
    while (biosBufferSize > 256 * KB && memcmp(biosBuffer, biosBuffer + biosBufferSize / 2, biosBufferSize / 2) == 0) {
        biosBufferSize /= 2;
    }
}

static void readStep(void) {
    if (isBusy(FlashErrorcodes_UnknownFlash)) {
        return;
    }
    biosBuffer[position] = FlashLowLevel_ReadByte(bufferStart + position);
    position++;
    if (position < biosBufferSize) {
        return;
    }

    position = 0;
    if (currentFlashTask == FlashTask_WriteSettings) {
        putSettingsInBuffer(getSettingsOffsetInFlash(), &xblastSettings);
        startPart(0);
        currentFlashOp = FlashOp_EraseInProgress;
    } else {
        if (readSizeIsGuess) {
            removeMirroredCopies();
        }
        currentFlashOp = FlashOp_Completed;
    }
}

void Flash_doNextStep(void) {
    switch (currentFlashOp) {
    case FlashOp_PendingOp:
        start();
        break;
    case FlashOp_EraseInProgress:
        eraseStep();
        break;
    case FlashOp_WriteInProgress:
        writeStep();
        break;
    case FlashOp_VerifyInProgress:
        verifyStep();
        break;
    case FlashOp_ReadInProgress:
        readStep();
        break;
    case FlashOp_Idle:
    case FlashOp_Completed:
    case FlashOp_Error:
        break;
    }
}

void Flash_finish(void) {
    debugSPIPrint(DEBUG_FLASH_DRIVER, "Flash job is over.\n");
    biosBufferSize   = 0;
    currentFlashOp   = FlashOp_Idle;
    flashErrorCode   = FlashErrorcodes_NoError;
    position         = 0;
    currentPart      = 0;
    partStart        = 0;
    isFinalCheck     = false;
    currentFlashTask = FlashTask_NoTask;
    switchOSBank(FlashBank_OSBank);
}

void Flash_cancel(void) {
    Flash_setError(FlashErrorcodes_UserAbort);
}

void Flash_setError(FlashErrorcodes errorCode) {
    currentFlashTask = FlashTask_WriteBios;
    setError(errorCode);
}

FlashProgress Flash_getProgress(void) {
    const uint32_t doneParts = currentPart * partSize; // These aren't done in order
    FlashProgress  result;

    result.currentFlashOp    = currentFlashOp;
    result.currentFlashTask  = currentFlashTask;
    result.flashErrorCode    = flashErrorCode;
    result.isFinalCheck      = isFinalCheck;
    result.progressInPercent = 0;
    result.verifiedInPercent = 0;
    if (biosBufferSize != 0) {
        result.progressInPercent = (doneParts + position - partStart + 1) * 100 / biosBufferSize;
        result.verifiedInPercent = doneParts * 100 / biosBufferSize;
    }
    return result;
}

uint32_t Flash_getPartCount(void) {
    return biosBufferSize / imageSize;
}

uint32_t Flash_getPartSize(void) {
    return imageSize;
}

// Starting a job

bool Flash_ReadDeviceInfo(void) {
    const bool isFound = currentFlashOp == FlashOp_Idle && FlashLowLevel_ReadDevice();

    Flash_finish();
    return isFound;
}

FlashProgress Flash_startReading(FlashBank bank) {
    if (currentFlashOp == FlashOp_Idle) {
        // A write protected device can't be identified, but it can be read.
        const bool isKnown   = FlashLowLevel_ReadDevice();
        const bool wholeChip = bank == FlashBank_FullTSOPBank || bank == FlashBank_NoBank;

        readSizeIsGuess      = wholeChip && isKnown == false;
        biosBufferSize       = readSizeIsGuess ? sizeof(biosBuffer) : Flash_getBankSize(bank);
        if (biosBufferSize > sizeof(biosBuffer)) {
            biosBufferSize = sizeof(biosBuffer);
        }
        bufferStart      = 0;
        currentFlashOp   = FlashOp_PendingOp;
        currentFlashTask = FlashTask_ReadBios;
    }

    return Flash_getProgress();
}

uint32_t getBiosBuffer(const uint8_t** const output) {
    *output = biosBuffer;
    return biosBufferSize;
}

static void resetErase(FlashBank bank) {
    eraseMethod      = ERASE_SECTOR;
    eraseBusyCount   = 0;
    eraseTries       = 0;
    chipEraseAllowed = Flash_getBankSize(bank) == flashDevice.type.size; // Not if there are other banks
}

// An image can be smaller than the bank, if repeating it fills the bank exactly
static bool isImageSizeValid(uint32_t size, uint32_t bankSize) {
    if (size == 0 || size % (256 * KB) != 0 || bankSize % size != 0) {
        return false;
    }
    return size <= bankSize && bankSize <= sizeof(biosBuffer) && bankSize <= flashDevice.type.size;
}

// Leaves the bank empty if there is no image
static FlashErrorcodes prepareWrite(const uint8_t* image, uint32_t size, FlashBank bank) {
    uint32_t bankSize;

    if (currentFlashOp != FlashOp_Idle) {
        debugSPIPrint(DEBUG_FLASH_DRIVER, "Error! There is already a flash job.\n");
        return FlashErrorcodes_UndefinedError;
    }
    if (canWriteBank(bank) == false) {
        debugSPIPrint(DEBUG_FLASH_DRIVER, "Not one of our banks, or not selected. bank=%02X\n", bank);
        return FlashErrorcodes_WriteProtect;
    }
    if (FlashLowLevel_ReadDevice() == false) {
        debugSPIPrint(DEBUG_FLASH_DRIVER, "Error! No known flash device. Write protected?\n");
        return isXecuter3() ? FlashErrorcodes_WriteProtect : FlashErrorcodes_UnknownFlash;
    }
    bankSize = Flash_getBankSize(bank);
    if (isImageSizeValid(size, bankSize) == false) {
        return FlashErrorcodes_FileSizeError;
    }

    isErasing = image == NULL;
    if (isErasing) {
        memset(biosBuffer, 0xFF, bankSize);
    } else {
        for (uint32_t i = 0; i < bankSize; i += size) {
            memcpy(biosBuffer + i, image, size);
        }
    }
    imageSize        = size;
    biosBufferSize   = bankSize;
    bufferStart      = 0;
    writtenBank      = bank;
    currentFlashOp   = FlashOp_PendingOp;
    currentFlashTask = FlashTask_WriteBios;
    resetErase(bank);
    return FlashErrorcodes_NoError;
}

// Puts the job in error if it couldn't be prepared, for the UI to report it
static FlashProgress finishRequest(FlashErrorcodes result) {
    flashErrorCode = result;
    if (result != FlashErrorcodes_NoError && currentFlashOp == FlashOp_Idle) {
        Flash_setError(result);
    }
    return Flash_getProgress();
}

static bool isEmpty(const uint8_t* data, uint32_t size) {
    for (uint32_t i = 0; i < size; i++) {
        if (data[i] != 0xFF) {
            return false;
        }
    }
    return true;
}

// The end of this bank also has the settings of XeniumOS and PrometheOS, and the EEPROM backup of XeniumOS. Our image is
// nearly empty there.
static void keepRecoveryData(void) {
    for (uint32_t block = RECOVERY_DATA_START; block < OS_IMAGE_SIZE; block += RECOVERY_DATA_BLOCK) {
        if (isEmpty(&biosBuffer[block], RECOVERY_DATA_BLOCK)) {
            for (uint32_t i = block; i < block + RECOVERY_DATA_BLOCK; i++) {
                biosBuffer[i] = FlashLowLevel_ReadByte(i);
            }
        }
    }
}

// Once the image is in biosBuffer
static void prepareSettings(uint32_t offset, FlashBank bank) {
    if (isXenium() && Xenium_isRecoveryBank(bank)) {
        if (offset != 0) {
            memset(&biosBuffer[offset], 0xFF, sizeof(XBlastSettings)); // An image that was read from another bank can have some
        }
        keepRecoveryData();
    } else if (bank != FlashBank_OSBank) {
        static XBlastSettings settings; // Too big for the stack

        settings = xblastSettings;
        readBankSettings(&settings); // Keep the ones it already has
        putSettingsInBuffer(offset, &settings);
    } else if (areSettingsInFlash()) {
        putSettingsInBuffer(offset, &xblastSettings);
    }
}

FlashProgress Flash_startWritingOS(const uint8_t* image, uint32_t size, FlashBank bank, bool skipChecks) {
    FlashErrorcodes result = skipChecks ? FlashErrorcodes_NoError : OSImage_check(image, size);

    if (result == FlashErrorcodes_NoError) {
        result = prepareWrite(image, size, bank);
    }
    if (result == FlashErrorcodes_NoError && size == OS_IMAGE_SIZE) {
        prepareSettings(OSImage_getSettingsOffset((const struct BiosIdentifier*)(image + size - sizeof(struct BiosIdentifier))), bank);
    }
    return finishRequest(result);
}

FlashProgress Flash_startWritingUserBank(const uint8_t* image, uint32_t size, FlashBank bank) {
    if (isSystemBank(bank)) {
        return finishRequest(FlashErrorcodes_WriteProtect); // Only for Flash_startWritingOS()
    }
    return finishRequest(prepareWrite(image, size, bank));
}

FlashProgress Flash_startWritingChip(const uint8_t* image, uint32_t size) {
    return Flash_startWritingUserBank(image, size, FlashBank_NoBank);
}

FlashProgress Flash_startErasing(FlashBank bank) {
    if (canEraseBank(bank) == false) {
        Flash_setError(FlashErrorcodes_WriteProtect);
        return Flash_getProgress();
    }
    return Flash_startWritingUserBank(NULL, 256 * KB, bank); // Repeated to fill the bank
}

static FlashErrorcodes prepareWriteSettings(void) {
    uint32_t offset;

    if (areSettingsInFlash() == false || canWriteBank(FlashBank_OSBank) == false) {
        debugSPIPrint(DEBUG_FLASH_DRIVER, "No settings in this bank. Aborting.\n");
        return FlashErrorcodes_WriteProtect;
    }
    if (FlashLowLevel_ReadDevice() == false) {
        return isXecuter3() ? FlashErrorcodes_WriteProtect : FlashErrorcodes_UnknownFlash;
    }
    offset = getSettingsOffsetInFlash();
    if (offset == 0) {
        debugSPIPrint(DEBUG_FLASH_DRIVER, "Flash does not contain XBlast OS image on selected bank. Aborting.\n");
        return FlashErrorcodes_FlashContentError;
    }

    resetErase(FlashBank_OSBank);
    biosBufferSize = getEraseSize();
    bufferStart    = offset & ~(biosBufferSize - 1); // Start of the block they are in
    currentFlashOp = FlashOp_PendingOp;
    return FlashErrorcodes_NoError;
}

FlashProgress Flash_startSavingSettings(void) {
    if (currentFlashOp == FlashOp_Idle) {
        currentFlashTask             = FlashTask_WriteSettings; // Also needed to report the errors
        const FlashErrorcodes result = prepareWriteSettings();

        if (result != FlashErrorcodes_NoError) {
            setError(result);
        }
    }
    return Flash_getProgress();
}

// Compare what is currently mapped at offset with the first 512KB of biosBuffer
static bool sameAsBiosBuffer(uint32_t offset) {
    for (uint32_t i = 0; i < 512 * KB; i++) {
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
    if (flashDevice.type.size != 1024 * KB) {
        return FlashErrorcodes_BankSwitchFailed;
    }

    // Remember what is visible now, then look at both banks.
    readModchipPins();
    isDriven = GenPurposeIOs.A19BufEn;
    for (uint32_t i = 0; i < 512 * KB; i++) {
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
        return sameAsBiosBuffer(512 * KB) ? FlashErrorcodes_NoError : FlashErrorcodes_BankSwitchFailed;
    }

    *verified = true;
    return FlashErrorcodes_NoError;
}

#ifdef DEV_FEATURES
uint32_t getBiosBufferSize(void) { return biosBufferSize; }
uint32_t getStartingOffset(void) { return bufferStart; }
uint32_t getCurrentAddr(void) { return position; }
uint32_t getEraseSequenceMethod(void) { return eraseMethod; }
uint32_t getEraseTries(void) { return eraseTries; }
#endif
