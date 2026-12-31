// SPDX-License-Identifier: GPL-2.0-or-later

#include "BiosIdentifier.h"
#include "BootFATX.h"
#include "DeveloperMenuActions.h"
#include "FlashDriver.h"
#include "FlashLowLevel.h"
#include "FlashMenuActions.h"
#include "FlashUi.h"
#include "ModchipRegisters.h"
#include "config.h"
#include "fakeFlash.h"
#include "fakes.h"
#include "lib/misc/threads.h"
#include "md5.h"
#include "string.h"
#include "tests.h"
#include "xblast/modchip/ModchipBanks.h"
#include "xblast/modchip/ModchipControl.h"
#include "xblast/settings/xblastSettingsDefs.h"
#include <stdlib.h>

#define KB 1024

// The original. The other tests only check what gets flashed.
void           __real_FlashFileFromBuffer(const uint8_t* buffer, uint32_t size, bool askConfirm);

static uint8_t image[1024 * KB];
static uint8_t before[1024 * KB];
static uint8_t expected[256 * KB];

// Same as pc_tools/imagebld makes
static void    makeOSImage(uint32_t biosSize) {
    struct BiosIdentifier* id = (struct BiosIdentifier*)&image[256 * KB - sizeof(struct BiosIdentifier)];
    MD5_CTX                md5;

    memset(image, 0xFF, 256 * KB);
    for (int i = 0; i < biosSize; i++) {
        image[i] = i * 13 + (i >> 9);
    }
    image[0]          = 0x09; // Start of a real BIOS
    image[3]          = 0xFF;
    id->HeaderVersion = CurrentHeaderVersion;
    id->Option1       = Option1_SaveSettingsLocationBit;
    id->BiosSize      = biosSize;
    strcpy(id->Name, PROG_NAME);
    MD5_Init(&md5);
    MD5_Update(&md5, image, biosSize);
    MD5_Final(id->MD5Hash, &md5);
}

static void resetWithFlash(uint16_t modchip) {
    resetXbox(modchip, false);
    resetFlash();
    Flash_Init();
}

static FlashErrorcodes finish(void) {
    FlashProgress progress = Flash_getProgress();

    for (int i = 0; i < 50000000 && progress.currentFlashOp != FlashOp_Completed && progress.currentFlashOp != FlashOp_Error; i++) {
        Flash_doNextStep();
        progress = Flash_getProgress();
    }
    Flash_finish();
    return progress.currentFlashOp == FlashOp_Completed ? FlashErrorcodes_NoError : progress.flashErrorCode;
}

static FlashErrorcodes flashOS(void) {
    memcpy(before, flashMemory, sizeof(before));
    switchOSBank(FlashBank_OSBank);
    Flash_startWritingOS(image, 256 * KB, FlashBank_OSBank, false);
    return finish();
}

static FlashErrorcodes flashBank(FlashBank bank, uint32_t size) {
    memcpy(before, flashMemory, sizeof(before));
    switchOSBank(bank);
    Flash_startWritingUserBank(image, size, bank);
    return finish();
}

static bool isUnchanged(uint32_t start, uint32_t size) {
    return memcmp(&flashMemory[start], &before[start], size) == 0;
}

static void testUserBanks(void) {
    startTest("Flash: each bank, without changing the others");
    resetWithFlash(MODCHIP_ID_V1);
    makeOSImage(150 * KB);
    memcpy(&image[256 * KB], image, 256 * KB);

    CHECK(flashBank(FlashBank_256Bank, 256 * KB) == FlashErrorcodes_NoError);
    CHECK(memcmp(&flashMemory[BANK256_START], image, 256 * KB) == 0);
    CHECK(isUnchanged(BANK512_START, 512 * KB) && isUnchanged(BANKOS_START, 256 * KB));

    // A small BIOS is repeated to fill the bank
    CHECK(flashBank(FlashBank_512Bank, 256 * KB) == FlashErrorcodes_NoError);
    CHECK(memcmp(&flashMemory[BANK512_START], image, 512 * KB) == 0);
    CHECK(isUnchanged(BANK256_START, 512 * KB));

    // Nothing to erase or write
    flashEraseCount = 0;
    CHECK(flashBank(FlashBank_512Bank, 512 * KB) == FlashErrorcodes_NoError);
    CHECK(flashEraseCount == 0);

    CHECK(flashBank(FlashBank_256Bank, 512 * KB) == FlashErrorcodes_FileSizeError);
    CHECK(flashBank(FlashBank_512Bank, 1024 * KB) == FlashErrorcodes_FileSizeError);
    CHECK(flashBank(FlashBank_256Bank, 256 * KB - 1) == FlashErrorcodes_FileSizeError);
    CHECK(flashBank(FlashBank_256Bank, 1 * KB) == FlashErrorcodes_FileSizeError);
    CHECK(flashBank(FlashBank_512Bank, 128 * KB) == FlashErrorcodes_FileSizeError);
    CHECK(isUnchanged(0, FLASH_SIZE));
}

static void testEraseBank(void) {
    FlashBank bank = FlashBank_256Bank;

    startTest("Flash: erasing the user banks");
    resetWithFlash(MODCHIP_ID_V1);
    xblastSettings.OSsettings.activeBank = BNKOS;
    xblastSettings.OSsettings.altBank    = BNK256;
    memset(flashMemory, 0x25, FLASH_SIZE);
    memcpy(before, flashMemory, sizeof(before));
    clearScreen();
    eraseBank(&bank);
    CHECK(contains(screen, "Erase bank1(256KB)?\n\2Eject button boot uses it!") && contains(screen, "Power") == false);
    CHECK(contains(screen, "Erasing successful"));
    CHECK(flashMemory[BANK256_START] == 0xFF && memcmp(&flashMemory[BANK256_START], &flashMemory[BANK256_START + 1], 256 * KB - 1) == 0);
    CHECK(isUnchanged(BANK512_START, 512 * KB) && isUnchanged(BANKOS_START, 256 * KB));

    bank = FlashBank_512Bank;
    memcpy(before, flashMemory, sizeof(before));
    clearScreen();
    eraseBank(&bank);
    CHECK(contains(screen, "Erase bank0(512KB)?") && contains(screen, "button") == false);
    CHECK(contains(screen, "This bank is erased in 2 parts of 256KB."));
    CHECK(flashMemory[BANK512_START] == 0xFF && memcmp(&flashMemory[BANK512_START], &flashMemory[BANK512_START + 1], 512 * KB - 1) == 0);
    CHECK(isUnchanged(BANK256_START, 512 * KB));

    // Can only erase the whole chip
    bank = FlashBank_256Bank;
    resetWithFlash(MODCHIP_ID_V1);
    memset(flashMemory, 0x25, FLASH_SIZE);
    memcpy(before, flashMemory, sizeof(before));
    flash.sectorErase = false;
    flash.blockErase  = false;
    clearScreen();
    eraseBank(&bank);
    CHECK(contains(screen, "Erasing failed") && isUnchanged(0, FLASH_SIZE));

    static const uint16_t modchips[] = {MODCHIP_ID_V1, MODCHIP_ID_V1_TSOP, MODCHIP_ID_X3, NO_MODCHIP};
    for (int i = 0; i < sizeof(modchips) / sizeof(modchips[0]); i++) {
        resetWithFlash(modchips[i]);
        CHECK(canEraseBank(FlashBank_256Bank) == (i == 0) && canEraseBank(FlashBank_512Bank) == (i == 0));
        CHECK(canEraseBank(FlashBank_OSBank) == false && canEraseBank(FlashBank_NoBank) == false);
        CHECK(canEraseBank(FlashBank_FullTSOPBank) == false && canEraseBank(FlashBank_SplitTSOP0Bank) == false);
        memcpy(before, flashMemory, sizeof(before));
        Flash_startErasing(FlashBank_OSBank);
        CHECK(finish() == FlashErrorcodes_WriteProtect && isUnchanged(0, FLASH_SIZE));
    }
}

static void testEraseMethods(void) {
    startTest("Flash: chips that erase differently");
    for (int i = 0; i < 3; i++) {
        resetWithFlash(MODCHIP_ID_V1);
        makeOSImage(150 * KB);
        if (i == 0) {
            flash.sectorErase = false; // 64KB blocks instead
        } else if (i == 1) {
            flash.sectorSize = 64 * KB;
        }
        CHECK(flashBank(FlashBank_256Bank, 256 * KB) == FlashErrorcodes_NoError);
        CHECK(flashEraseCount == (i == 2 ? 64 : 4));
        CHECK(memcmp(&flashMemory[BANK256_START], image, 256 * KB) == 0);
        CHECK(isUnchanged(BANK512_START, 512 * KB) && isUnchanged(BANKOS_START, 256 * KB));
    }

    // Only the whole chip can be erased. Fine with a single bank, not when there are others.
    resetWithFlash(MODCHIP_ID_V1);
    flash.sectorErase = false;
    flash.blockErase  = false;
    CHECK(flashBank(FlashBank_256Bank, 256 * KB) == FlashErrorcodes_FailedErase);
    CHECK(isUnchanged(0, FLASH_SIZE));

    resetWithFlash(NO_MODCHIP);
    flash.sectorErase = false;
    flash.blockErase  = false;
    memcpy(before, flashMemory, sizeof(before));
    Flash_startWritingChip(image, 256 * KB);
    CHECK(finish() == FlashErrorcodes_NoError);
    CHECK(memcmp(flashMemory, image, 256 * KB) == 0 && memcmp(&flashMemory[768 * KB], image, 256 * KB) == 0);
}

// Its chip has 2MB, only the first one is used
static void testXecuter3(void) {
    static uint8_t secondMB[1024 * KB];
    const uint8_t* data;

    startTest("Flash: the 2MB chip of a Xecuter 3");
    memset(secondMB, 0x3C, sizeof(secondMB));
    for (int i = 0; i < 2; i++) {
        resetWithFlash(MODCHIP_ID_X3);
        makeOSImage(150 * KB);
        flash.size       = X3_FLASH_SIZE;
        flash.sectorSize = 64 * KB;
        memcpy(&flashMemory[1024 * KB], secondMB, sizeof(secondMB));
        memcpy(before, flashMemory, sizeof(before));
        CHECK(Flash_ReadDeviceInfo() && flashDevice.type.size == X3_FLASH_SIZE);
        CHECK(strcmp(flashDevice.type.name, "Xecuter 3(CE)") == 0);
        CHECK(Flash_getBankSize(FlashBank_NoBank) == 1024 * KB);

        // Erasing the whole chip would also erase the second MB
        flash.sectorErase = i == 0;
        flash.blockErase  = i == 0;
        Flash_startWritingChip(image, 256 * KB);
        CHECK(finish() == (i == 0 ? FlashErrorcodes_NoError : FlashErrorcodes_FailedErase));
        for (int copy = 0; copy < 4 && i == 0; copy++) {
            CHECK(memcmp(&flashMemory[copy * 256 * KB], image, 256 * KB) == 0);
        }
        CHECK(i == 0 || isUnchanged(0, 1024 * KB));
        CHECK(memcmp(&flashMemory[1024 * KB], secondMB, sizeof(secondMB)) == 0);
    }

    Flash_startReading(FlashBank_NoBank);
    while (Flash_getProgress().currentFlashOp != FlashOp_Completed) {
        Flash_doNextStep();
    }
    CHECK(getBiosBuffer(&data) == 1024 * KB && memcmp(data, flashMemory, 1024 * KB) == 0);
    Flash_finish();

    // Another chip of this size
    resetWithFlash(NO_MODCHIP);
    flash.size = X3_FLASH_SIZE;
    CHECK(Flash_ReadDeviceInfo() && flashDevice.type.size == X3_FLASH_SIZE);
    CHECK(strcmp(flashDevice.type.name, "SST_49LF160C") == 0);
    Flash_startWritingChip(image, 256 * KB);
    CHECK(finish() == FlashErrorcodes_NoError && memcmp(&flashMemory[768 * KB], image, 256 * KB) == 0);
    CHECK(memcmp(&flashMemory[1024 * KB], secondMB, sizeof(secondMB)) == 0);
}

// The Xbox starts with the first 256KB of a 1MB chip, and loads the rest of the BIOS from the last 256KB
static bool canBoot(const uint8_t* bios) {
    return memcmp(flashMemory, bios, 256 * KB) == 0 && memcmp(&flashMemory[768 * KB], bios, 256 * KB) == 0;
}

static void testPowerCut(void) {
    static uint8_t oldBios[256 * KB];
    uint32_t       steps       = 0;
    uint8_t        lastPercent = 0;
    bool           isOldGone = false, isMiddleFirst = false, isForward = true, isOnePart = true;
    FlashProgress  progress;

    startTest("Flash: a power cut while flashing a 1MB chip");
    resetWithFlash(NO_MODCHIP);
    flash.sectorSize = 64 * KB;
    for (int i = 0; i < FLASH_SIZE; i++) {
        flashMemory[i] = (i % (256 * KB)) * 7 + 3;
    }
    memcpy(oldBios, flashMemory, sizeof(oldBios));
    makeOSImage(150 * KB);

    progress = Flash_startWritingChip(image, 256 * KB);
    for (; progress.currentFlashOp != FlashOp_Completed && progress.currentFlashOp != FlashOp_Error; steps++) {
        Flash_doNextStep();
        progress = Flash_getProgress();
        if (steps % 4096 == 0) {
            int unfinished = 0;

            for (int part = 0; part < 4; part++) {
                const uint8_t* data = &flashMemory[part * 256 * KB];

                unfinished += memcmp(data, oldBios, 256 * KB) != 0 && memcmp(data, image, 256 * KB) != 0;
            }
            isOnePart = isOnePart && unfinished <= 1;
            if (isOldGone == false && canBoot(oldBios) == false) {
                isOldGone     = true;
                isMiddleFirst = memcmp(&flashMemory[256 * KB], image, 256 * KB) == 0 && memcmp(&flashMemory[512 * KB], image, 256 * KB) == 0;
            }
            if (progress.currentFlashOp == FlashOp_EraseInProgress) {
                isForward   = isForward && progress.progressInPercent >= lastPercent;
                lastPercent = progress.progressInPercent;
            }
        }
    }
    CHECK(finish() == FlashErrorcodes_NoError);
    for (int part = 0; part < 4; part++) {
        CHECK(memcmp(&flashMemory[part * 256 * KB], image, 256 * KB) == 0);
    }
    CHECK(isOnePart);
    CHECK(isForward && lastPercent > 75 && lastPercent <= 100);
    CHECK(isMiddleFirst); // The old BIOS worked until then

    // A failure in the middle ends it before the BIOS that boots is touched
    for (int i = 0; i < FLASH_SIZE; i++) {
        flashMemory[i] = oldBios[i % (256 * KB)];
    }
    flash.brokenByte = 300 * KB;
    Flash_startWritingChip(image, 256 * KB);
    CHECK(finish() == FlashErrorcodes_FailedVerify);
    CHECK(canBoot(oldBios));

    // The middle is already empty, so it's written before finding out that only the whole chip can be erased
    resetWithFlash(NO_MODCHIP);
    flash.sectorErase = false;
    flash.blockErase  = false;
    memset(&flashMemory[256 * KB], 0xFF, 512 * KB);
    Flash_startWritingChip(image, 256 * KB);
    CHECK(finish() == FlashErrorcodes_NoError);
    CHECK(flashEraseCount == 1);
    for (int part = 0; part < 4; part++) {
        CHECK(memcmp(&flashMemory[part * 256 * KB], image, 256 * KB) == 0);
    }
}

static void testFlashFailures(void) {
    startTest("Flash: failures are reported");
    resetWithFlash(MODCHIP_ID_V1);
    makeOSImage(150 * KB);
    flash.brokenByte = BANK256_START + 1000;
    CHECK(flashBank(FlashBank_256Bank, 256 * KB) == FlashErrorcodes_FailedVerify);

    resetWithFlash(MODCHIP_ID_V1);
    flash.isWriteProtected = true;
    CHECK(flashBank(FlashBank_256Bank, 256 * KB) == FlashErrorcodes_UnknownFlash);
    CHECK(isUnchanged(0, FLASH_SIZE));

    resetWithFlash(MODCHIP_ID_X3);
    flash.isWriteProtected = true;
    Flash_startWritingChip(image, 256 * KB);
    CHECK(finish() == FlashErrorcodes_WriteProtect);
}

static void flashOnScreen(void) {
    clearScreen();
    currentFlashBank = FlashBank_256Bank;
    __real_FlashFileFromBuffer(image, 256 * KB, true);
}

static void testBrokenChip(void) {
    startTest("Flash: gives up when a chip can't be erased or written");
    for (int i = 0; i < 2; i++) {
        resetWithFlash(MODCHIP_ID_V1);
        makeOSImage(150 * KB);
        flash.readTime  = 1;
        flash.staysBusy = i == 1;
        flash.stuckByte = BANK256_START + 5000;
        flashOnScreen();
        CHECK(contains(screen, "Erasing failed, please reflash."));
        CHECK(flashEraseCount == (i == 0 ? 7 : 2)); // The first sector, the second one, then 5 tries for this byte
        CHECK(isUnchanged(BANK512_START, 512 * KB) && isUnchanged(BANKOS_START, 256 * KB));
        CHECK(FlashLowLevel_ReadByte(0) == flashMemory[BANKOS_START]);

        // The next try is fine
        flash.stuckByte = -1;
        CHECK(flashBank(FlashBank_256Bank, 256 * KB) == FlashErrorcodes_NoError);
        CHECK(memcmp(&flashMemory[BANK256_START], image, 256 * KB) == 0);
    }

    resetWithFlash(MODCHIP_ID_V1);
    flash.readTime   = 1;
    flash.staysBusy  = true;
    flash.brokenByte = BANK256_START + 1000;
    flashOnScreen();
    CHECK(contains(screen, "Programming failed, please reflash."));

    xblastSettings.OSsettings.fanSpeed = 44;
    flash.brokenByte                   = -1;
    CHECK(flashOS() == FlashErrorcodes_NoError);
    flash.stuckByte = BANKOS_START + 192 * KB;
    Flash_startSavingSettings();
    CHECK(finish() == FlashErrorcodes_NoError); // Nothing to erase
    xblastSettings.OSsettings.fanSpeed = 99;
    Flash_startSavingSettings();
    CHECK(finish() == FlashErrorcodes_FailedErase);

    // The time a job was aborted for doesn't count
    resetWithFlash(MODCHIP_ID_V1);
    switchOSBank(FlashBank_256Bank);
    Flash_startWritingUserBank(image, 256 * KB, FlashBank_256Bank);
    Flash_doNextStep();
    Flash_doNextStep();
    Flash_finish();
    fakeTime += 1000 * 1000;
    CHECK(flashBank(FlashBank_256Bank, 256 * KB) == FlashErrorcodes_NoError);
}

static void testErrorScreen(void) {
    startTest("Flash: errors on screen, with what the chip reports");
    resetWithFlash(MODCHIP_ID_V1);
    makeOSImage(150 * KB);
    image[0]       = 0x09; // Start of a real BIOS
    image[3]       = 0xFF;

    flash.is28xxx  = true;
    flash.hasNoVpp = true;
    flashOnScreen();
    CHECK(contains(screen, "Erasing failed, please reflash.\nThis chip requires +5V on pin 11 (Vpp)."));

    // Also when saving settings, over older ones
    flash.hasNoVpp = false;
    memcpy(&flashMemory[BANKOS_START], image, 256 * KB);
    xblastSettings.OSsettings.fanSpeed = 50;
    CHECK(SaveXBlastOSSettings());
    flash.hasNoVpp                     = true;
    xblastSettings.OSsettings.fanSpeed = 60;
    clearScreen();
    CHECK(SaveXBlastOSSettings() == false);
    CHECK(contains(screen, "Erasing failed") && contains(screen, "+5V on pin 11"));
    CHECK(contains(screen, "Saving Settings to flash.")); // Not only the first time

    // Not the previous error
    flash.hasNoVpp   = false;
    flash.brokenByte = BANK256_START + 1000;
    flashOnScreen();
    CHECK(contains(screen, "Verification failed, please reflash.\nChip status: 0x90") && contains(screen, "+5V") == false);

    flash.hasNoVpp   = true;
    flash.brokenByte = -1;
    memset(&flashMemory[BANK256_START], 0x25, 256 * KB);
    flashOnScreen();
    CHECK(contains(screen, "+5V"));
    flash.isWriteProtected = true;
    flashOnScreen();
    CHECK(contains(screen, "Unknown flash device.") && contains(screen, "+5V") == false);

    resetWithFlash(MODCHIP_ID_V1);
    flashOnScreen();
    CHECK(contains(screen, "Flashing successful") && contains(screen, "failed") == false);

    // Nothing more to say on other chips
    flash.brokenByte = BANK256_START + 1000;
    memset(&flashMemory[BANK256_START], 0x25, 256 * KB);
    flashOnScreen();
    CHECK(contains(screen, "Verification failed, please reflash.") && contains(screen, "Chip status") == false);
}

static uint8_t  smallStack[THREAD_STACK_SIZE] __attribute__((aligned(16)));
static Thread   overflowing;
static FlashOp  overflowOp; // When it happens
static uint32_t overflowRuns, loopsAfterOverflow;
static bool     isStoppedEarly;

static void     overflow(void) {
    while (true) {
        overflowRuns++;
        smallStack[0] = 0;
        yieldThread();
    }
}

// Like USBPoll()
static void pollOverflowing(void) {
    const FlashOp op = Flash_getProgress().currentFlashOp;

    if (op == overflowOp || overflowRuns > 0) {
        runThread(&overflowing);
        loopsAfterOverflow++;
    }
    if (errorsShown > 0 && op != FlashOp_Completed && op != FlashOp_Error) {
        isStoppedEarly = true;
    }
}

static void flashWithOverflow(FlashOp op) {
    overflowOp         = op;
    overflowRuns       = 0;
    loopsAfterOverflow = 0;
    isStoppedEarly     = false;
    errorsShown        = 0;
    startThread(&overflowing, "USB", overflow, smallStack, sizeof(smallStack));
    onLoop = pollOverflowing;
    flashOnScreen();
    onLoop = NULL;
}

static void testStackOverflow(void) {
    static const FlashOp ops[] = {FlashOp_PendingOp, FlashOp_EraseInProgress, FlashOp_WriteInProgress, FlashOp_VerifyInProgress};

    startTest("Flash: finishes when a thread runs out of stack");
    for (int i = 0; i < sizeof(ops) / sizeof(ops[0]); i++) {
        resetWithFlash(MODCHIP_ID_V1);
        makeOSImage(150 * KB);
        memset(&flashMemory[BANK256_START], 0x25, 256 * KB);
        flashWithOverflow(ops[i]);
        CHECK(overflowRuns == 1 && loopsAfterOverflow > 1000); // Not again, but the flash job goes on
        CHECK(memcmp(&flashMemory[BANK256_START], image, 256 * KB) == 0 && contains(screen, "Flashing successful"));
        CHECK(errorsShown == 1 && isStoppedEarly == false);
        CHECK(strcmp(lastError, "The thread \"USB\" needs more stack.\n\nThe flash job was finished first, it's complete.") == 0);
    }

    // A chip that fails
    memset(&flashMemory[BANK256_START], 0x25, 256 * KB);
    flash.brokenByte = BANK256_START + 1000;
    flashWithOverflow(FlashOp_EraseInProgress);
    CHECK(overflowRuns == 1 && errorsShown == 1 && isStoppedEarly == false);
    CHECK(contains(screen, "please reflash.") && contains(lastError, "The flash job failed!"));

    // Without a job, right away
    errorsShown = 0;
    startThread(&overflowing, "USB", overflow, smallStack, sizeof(smallStack));
    runThread(&overflowing);
    CHECK(errorsShown == 1 && strcmp(lastError, "The thread \"USB\" needs more stack.") == 0);
    runThread(&overflowing);
    CHECK(errorsShown == 1);
    errorsShown = 0;
}

// Returns true if this is asked, and if nothing gets flashed after refusing
static bool isCancelled(bool askConfirm, const char* question) {
    memcpy(before, flashMemory, sizeof(before));
    clearScreen();
    isDialogRefused = true;
    __real_FlashFileFromBuffer(image, 256 * KB, askConfirm);
    isDialogRefused = false;
    return contains(screen, question) && contains(screen, "Updating") == false && isUnchanged(0, sizeof(before));
}

static void testCancel(void) {
    static const struct {
        uint16_t    modchip;
        FlashBank   bank;
        const char* question;
    } targets[] = {
        {     MODCHIP_ID_V1,       FlashBank_OSBank,   "Confirm update XBlast OS?"},
        {     MODCHIP_ID_V1,      FlashBank_512Bank, "Confirm flash bank0(512KB)?"},
        {     MODCHIP_ID_V1,      FlashBank_256Bank, "Confirm flash bank1(256KB)?"},
        {MODCHIP_ID_V1_TSOP, FlashBank_FullTSOPBank,       "Confirm TSOP (whole)?"},
        {        NO_MODCHIP,       FlashBank_OSBank,  "Confirm flash active bank?"},
    };

    startTest("Flash: nothing happens when a question is cancelled");
    makeOSImage(150 * KB);
    for (int i = 0; i < sizeof(targets) / sizeof(targets[0]); i++) {
        resetWithFlash(targets[i].modchip);
        currentFlashBank = targets[i].bank;
        CHECK(isCancelled(true, targets[i].question));
    }

    // Split TSOP, with the same in both banks
    resetWithFlash(MODCHIP_ID_V1_TSOP);
    memset(flashMemory, 0x25, FLASH_SIZE);
    xblastSettings.OSsettings.TSOPcontrol = 1;
    currentFlashBank                      = FlashBank_SplitTSOP0Bank;
    CHECK(isCancelled(true, "Both TSOP banks are the same.") && contains(screen, "Confirm TSOP") == false);

    // The web server doesn't ask, except for a downgrade
    struct BiosIdentifier* id = (struct BiosIdentifier*)&image[256 * KB - sizeof(struct BiosIdentifier)];
    MD5_CTX                md5;
    id->HeaderVersion = HeaderVersionV1;
    MD5_Init(&md5);
    MD5_Update(&md5, image, 252 * KB);
    MD5_Final(id->MD5Hash, &md5);
    resetWithFlash(MODCHIP_ID_V1);
    currentFlashBank = FlashBank_OSBank;
    CHECK(isCancelled(false, "Downgrade XBlast OS version?") && contains(screen, "Confirm update") == false);

    resetWithFlash(MODCHIP_ID_V1);
    xblastSettings.OSsettings.activeBank = BNKOS;
    memset(flashMemory, 0x25, FLASH_SIZE);
    memcpy(before, flashMemory, sizeof(before));
    clearScreen();
    isDialogRefused = true;
    EraseUserBank(FlashBank_512Bank);
    isDialogRefused = false;
    CHECK(strcmp(screen, "Erase bank0(512KB)?") == 0 && isUnchanged(0, sizeof(before)));
}

static void testProgressBar(void) {
    startTest("Flash: colors of the progress bar");
    resetWithFlash(MODCHIP_ID_V1);
    makeOSImage(150 * KB);
    image[0] = 0x09; // Start of a real BIOS
    image[3] = 0xFF;
    memset(progressBar, 0, sizeof(progressBar));
    clearScreen();
    currentFlashBank = FlashBank_512Bank; // In two parts
    __real_FlashFileFromBuffer(image, 256 * KB, true);
    CHECK(contains(screen, "Flashing successful"));
    CHECK(contains(screen, "This bank is flashed in 2 parts of 256KB."));
    for (int i = 0; i < 100; i++) {
        CHECK(strcmp(progressBar[i], "ygpb") == 0); // Erased, written, verified, final check
    }

    // A single part is only verified once
    memset(progressBar, 0, sizeof(progressBar));
    clearScreen();
    currentFlashBank = FlashBank_256Bank;
    __real_FlashFileFromBuffer(image, 256 * KB, true);
    CHECK(contains(screen, "Flashing successful") && contains(screen, "parts of") == false);
    for (int i = 0; i < 100; i++) {
        CHECK(strcmp(progressBar[i], "ygp") == 0);
    }
}

// The parts are as big as the file. The part that isn't being flashed has the old or the new BIOS.
static void testPartSize(void) {
    static const struct {
        uint32_t size;
        int      partCount;
    } files[] = {
        { 256 * KB, 4},
        { 512 * KB, 2},
        {1024 * KB, 1},
    };

    startTest("Flash: parts as big as the file");
    for (int i = 0; i < 3; i++) {
        const uint32_t size          = files[i].size;
        int            maxUnfinished = 0;
        FlashProgress  progress;

        resetWithFlash(NO_MODCHIP);
        makeOSImage(150 * KB);
        for (uint32_t j = 256 * KB; j < size; j++) {
            image[j] = j * 5 + j / (256 * KB);
        }
        image[0] = 0x09; // Start of a real BIOS
        image[3] = 0xFF;
        memcpy(before, flashMemory, sizeof(before));

        progress = Flash_startWritingChip(image, size);
        CHECK(Flash_getPartCount() == files[i].partCount && Flash_getPartSize() == size);
        for (int step = 0; progress.currentFlashOp != FlashOp_Completed && progress.currentFlashOp != FlashOp_Error; step++) {
            Flash_doNextStep();
            progress = Flash_getProgress();
            CHECK(progress.progressInPercent <= 100);
            if (step % 4096 == 0) {
                int unfinished = 0;

                for (uint32_t start = 0; start < FLASH_SIZE; start += size) {
                    unfinished += memcmp(&flashMemory[start], &before[start], size) != 0 && memcmp(&flashMemory[start], image, size) != 0;
                }
                maxUnfinished = unfinished > maxUnfinished ? unfinished : maxUnfinished;
            }
        }
        CHECK(finish() == FlashErrorcodes_NoError && maxUnfinished == 1);
        for (uint32_t start = 0; start < FLASH_SIZE; start += size) {
            CHECK(memcmp(&flashMemory[start], image, size) == 0);
        }
    }
}

static void reset28xxx(void) {
    resetWithFlash(MODCHIP_ID_V1);
    flash.is28xxx = true;
}

static void test28xxx(void) {
    startTest("Flash: 28xxx chips");
    reset28xxx();
    makeOSImage(150 * KB);
    image[0] = 0x09;
    image[3] = 0xFF;
    CHECK(flashBank(FlashBank_256Bank, 256 * KB) == FlashErrorcodes_NoError);
    CHECK(flashEraseCount == 4);
    CHECK(memcmp(&flashMemory[BANK256_START], image, 256 * KB) == 0);
    CHECK(isUnchanged(BANK512_START, 512 * KB) && isUnchanged(BANKOS_START, 256 * KB));

    // The locks are also found the first time the chip is identified
    reset28xxx();
    flash.isLocked = true;
    memcpy(before, flashMemory, sizeof(before));
    for (int i = 0; i < 2; i++) {
        flashOnScreen();
        CHECK(contains(screen, "Erasing failed, please reflash.\nMaster Lock SET  Block(64KB) Locks: 1111111111111111"));
    }
    CHECK(isUnchanged(0, FLASH_SIZE));
    flash.isLocked = false;
    flashOnScreen();
    CHECK(contains(screen, "Flashing successful"));

    reset28xxx();
    flash.blockErase = false;
    flashOnScreen();
    CHECK(contains(screen, "Erasing failed, please reflash.\nChip status: 0xA0"));
    flash.isLocked = true; // But that's not why it fails
    flashOnScreen();
    CHECK(contains(screen, "Erasing failed, please reflash.\nChip status: 0xA0"));

    // Nothing to erase, it only fails to write
    reset28xxx();
    flash.hasNoVpp = true;
    memset(&flashMemory[BANK256_START], 0xFF, 256 * KB);
    flashOnScreen();
    CHECK(contains(screen, "Verification failed, please reflash.\nThis chip requires +5V"));
}

static void testOSUpdate(void) {
    XBlastSettings saved;

    startTest("Flash: XBlast OS updates are checked, and keep the settings");
    resetWithFlash(MODCHIP_ID_V1);
    makeOSImage(150 * KB);
    image[5000] ^= 1;
    CHECK(flashOS() == FlashErrorcodes_MD5Mismatch);
    makeOSImage(150 * KB);
    image[256 * KB - sizeof(struct BiosIdentifier) + offsetof(struct BiosIdentifier, Name)] = 'Y';
    CHECK(flashOS() == FlashErrorcodes_InvalidUpdateFile);
    CHECK(isUnchanged(0, FLASH_SIZE));

    makeOSImage(150 * KB);
    xblastSettings.OSsettings.fanSpeed = 44;
    CHECK(flashOS() == FlashErrorcodes_NoError);
    CHECK(memcmp(&flashMemory[BANKOS_START], image, 150 * KB) == 0);
    CHECK(isUnchanged(BANK512_START, 512 * KB) && isUnchanged(BANK256_START, 256 * KB));

    memcpy(&saved, &xblastSettings, sizeof(saved));
    memset(&xblastSettings, 0, sizeof(xblastSettings));
    CHECK(bootReadXBlastOSSettings());
    CHECK(memcmp(&saved, &xblastSettings, sizeof(saved)) == 0);

    // The BIOS can't be larger than the file
    makeOSImage(150 * KB);
    ((struct BiosIdentifier*)&image[256 * KB - sizeof(struct BiosIdentifier)])->BiosSize = 0xFFFFFFF0;
    CHECK(flashOS() == FlashErrorcodes_InvalidUpdateFile);
    CHECK(isUnchanged(0, FLASH_SIZE));
}

static void testSaveSettings(void) {
    startTest("Flash: saving settings keeps XBlast OS and the other banks");
    for (int i = 0; i < 5; i++) {
        // After the BIOS, or at 192KB for a small one
        const uint32_t biosSize = i == 0 ? 150 * KB : 203 * KB + 7;
        const uint32_t offset   = i == 0 ? 192 * KB : 204 * KB;

        resetWithFlash(MODCHIP_ID_V1);
        flash.sectorErase = i != 2;
        flash.sectorSize  = i == 3 ? 64 * KB : 4 * KB;
        flash.is28xxx     = i == 4;
        makeOSImage(biosSize);
        CHECK(flashOS() == FlashErrorcodes_NoError);
        for (int speed = 30; speed < 36; speed++) {
            memcpy(expected, &flashMemory[BANKOS_START], sizeof(expected));
            memcpy(before, flashMemory, sizeof(before));
            xblastSettings.OSsettings.fanSpeed = speed;
            Flash_startSavingSettings();
            CHECK(finish() == FlashErrorcodes_NoError);
            memcpy(&expected[offset], &xblastSettings, sizeof(xblastSettings));
            CHECK(memcmp(&flashMemory[BANKOS_START], expected, sizeof(expected)) == 0);
            CHECK(isUnchanged(0, BANKOS_START));

            xblastSettings.OSsettings.fanSpeed = 0;
            CHECK(bootReadXBlastOSSettings() && xblastSettings.OSsettings.fanSpeed == speed);
        }
    }

    // Only the whole chip can be erased. It must not take the other banks with it.
    memcpy(before, flashMemory, sizeof(before));
    flash.sectorErase                  = false;
    flash.blockErase                   = false;
    xblastSettings.OSsettings.fanSpeed = 60;
    Flash_startSavingSettings();
    CHECK(finish() == FlashErrorcodes_FailedErase);
    CHECK(isUnchanged(0, FLASH_SIZE));

    // Damaged settings are replaced by the default ones
    flashMemory[BANKOS_START + 204 * KB + 20] ^= 1;
    CHECK(bootReadXBlastOSSettings() == false);
    CHECK(xblastSettings.settingsVersion == CurrentSettingsVersionNumber);

    // It's fine when the chip only has XBlast OS
    resetWithFlash(NO_MODCHIP);
    flash.size = 256 * KB;
    makeOSImage(150 * KB);
    CHECK(flashOS() == FlashErrorcodes_NoError);
    flash.sectorErase                  = false;
    flash.blockErase                   = false;
    xblastSettings.OSsettings.fanSpeed = 60;
    Flash_startSavingSettings();
    CHECK(finish() == FlashErrorcodes_NoError);
    CHECK(memcmp(flashMemory, image, 150 * KB) == 0);
    CHECK(bootReadXBlastOSSettings() && xblastSettings.OSsettings.fanSpeed == 60);

    // Another BIOS in this bank
    resetWithFlash(MODCHIP_ID_V1);
    memcpy(before, flashMemory, sizeof(before));
    Flash_startSavingSettings();
    CHECK(finish() == FlashErrorcodes_FlashContentError);
    CHECK(isUnchanged(0, FLASH_SIZE));
}

static bool isDumped(const char* name, const uint8_t* content, uint32_t size) {
    FATXPartition* partition = FATXOpenDrive(0, 'E');
    FATXFILEINFO   file;
    bool           same = false;

    if (LoadFATXFile(partition, name, &file)) {
        same = file.fileSize == size && memcmp(file.buffer, content, size) == 0;
        free(file.buffer);
    }
    CloseFATXPartition(partition);
    return same;
}

static void testDump(void) {
    static const FlashBank banks[]   = {FlashBank_512Bank, FlashBank_256Bank, FlashBank_OSBank};
    FlashBank              wholeChip = FlashBank_NoBank;

    startTest("Flash: BIOS dumps");
    resetWithFlash(MODCHIP_ID_V1);
    formatDisk();
    for (int i = 0; i < 3; i++) {
        SELECT("E:|Save in \\XBlast\\bios", dumpBank((void*)&banks[i]));
    }
    CHECK(isDumped("\\XBlast\\bios\\bank0_1.bin", &flashMemory[BANK512_START], 512 * KB));
    CHECK(isDumped("\\XBlast\\bios\\bank1_1.bin", &flashMemory[BANK256_START], 256 * KB));
    CHECK(isDumped("\\XBlast\\bios\\bank2_1.bin", &flashMemory[BANKOS_START], 256 * KB));

    // A write protected chip has an unknown size. Only what is unique is kept.
    resetWithFlash(NO_MODCHIP);
    formatDisk();
    flash.isWriteProtected = true;
    for (int i = 0; i < FLASH_SIZE; i++) {
        flashMemory[i] = (i % (256 * KB)) >> 10;
    }
    SELECT("E:|Save in \\XBlast\\bios", dumpBank(&wholeChip));
    CHECK(isDumped("\\XBlast\\bios\\bios_1.bin", flashMemory, 256 * KB));
}

static void testBiosIdentifier(void) {
    struct BiosIdentifier* id;

    startTest("Developer tools: BIOS identifier");
    resetWithFlash(MODCHIP_ID_V1);
    id = (struct BiosIdentifier*)&flashMemory[BANKOS_START + 256 * KB - sizeof(struct BiosIdentifier)];
    memset(id, 'x', sizeof(*id)); // The texts aren't terminated
    memcpy(id->Magic, "AUTO", 4);
    memcpy(id->Name, "12345678901234567890123456789012", 32);
    id->VideoEncoder = 5;
    id->BiosSize     = 123456;
    printBiosIdentifier(NULL);
    CHECK(contains(screen, "Magic : AUTO\n") && contains(screen, "Video Encoder : 05\n"));
    CHECK(contains(screen, "Bios Size : 123456\n") && contains(screen, "Name : 12345678901234567890123456789012\n"));
}

void testFlash(void) {
    testUserBanks();
    testEraseBank();
    testEraseMethods();
    testXecuter3();
    testPowerCut();
    testFlashFailures();
    testBrokenChip();
    testErrorScreen();
    testStackOverflow();
    testCancel();
    testProgressBar();
    testPartSize();
    test28xxx();
    testOSUpdate();
    testSaveSettings();
    testDump();
    testBiosIdentifier();
}
