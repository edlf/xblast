// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * FlashUi.c
 *
 *  Created on: Dec 12, 2016
 *      Author: cromwelldev
 */

#include "FlashUi.h"
#include "BootVideo.h"
#include "FlashDriver.h"
#include "FlashMenuActions.h"
#include "MenuActions.h"
#include "drivers/usb/sys/xpad.h"
#include "i2c.h"
#include "lib/misc/backgroundTasks.h"
#include "lib/misc/print.h"
#include "lpcmod_v1.h"
#include "statusMessages.h"
#include "string.h"
#include "video.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/menu/misc/ConfirmDialog.h"
#include "xblast/menu/misc/ProgressBar.h"
#include "xblast/modchip/BootLPCMod.h"
#include "xblast/modchip/Xenium.h"
#include "xblast/modchip/XeniumBanks.h"

static bool mustRestart = false; // After the job, if it worked
static bool isErasing   = false; // Instead of flashing

static bool isJobRunning(FlashProgress progress) {
    return progress.currentFlashOp != FlashOp_Idle &&
           progress.currentFlashOp != FlashOp_Completed &&
           progress.currentFlashOp != FlashOp_Error;
}

static FlashProgress doNextStep(void) {
    runBackgroundTasks();
    Flash_executeFlashFSM();
    return Flash_getProgress();
}

static void showWarning(void) {
    const uint32_t partCount = Flash_getPartCount();
    const char*    title     = "Updating BIOS bank...";

    if (isErasing) {
        title = "Erasing bank...";
    } else if (mustRestart) {
        title = (isXBlastOnLPC() || isXenium()) ? "Updating XBlast OS..." : "Updating flash bank...";
    }

    UiHeader(title);
    textColor = getTheme()->text;
    printk("\nWARNING!\n");
    printk("Do not turn off your console during this process!\n");
    if (mustRestart) {
        printk("Your console should automatically reboot when this\n");
        printk("is done.  However, if it does not, please manually\n");
        printk("do so by pressing the power button once the LED has\n");
        printk("turned flashing amber (oxox)\n");
    }
    if (partCount > 1) {
        printk("\nThis bank is %s in %u parts of 256KB.\n", isErasing ? "erased" : "flashed", partCount);
    }
}

// What's verified stays purple while the next part is flashed. Then the final check fills it with blue.
static void drawFlashProgress(FlashProgress progress) {
    uint32_t color = COLOR_PURPLE;

    if (progress.currentFlashOp == FlashOp_EraseInProgress) {
        color = COLOR_YELLOW;
    } else if (progress.currentFlashOp == FlashOp_WriteInProgress) {
        color = COLOR_GREEN;
    } else if (progress.isFinalCheck) {
        color = COLOR_BLUE;
    }

    DisplayTwoColorProgressBar(progress.verifiedInPercent, progress.progressInPercent, 100, COLOR_PURPLE, color);
}

#ifndef DEV_FEATURES
static void restart(void) {
    debugSPIPrint(DEBUG_FLASH_UI, "Flash update sequence restart system\n");
    inputLED();
    Flash_freeFlashFSM();
    printk("\n\nStopping the hard drive...");
    I2CRebootSlow();
    while (1)
        ;
}
#endif

static void showSuccess(void) {
    UiHeader(isErasing ? "Erasing success..." : "Flashing success...");
    textColor = getTheme()->text;
    printk("\n");
    printSuccessMark();
    printk("\n%s successful", isErasing ? "Erasing" : "Flashing");
    if (isXenium() && XeniumBanks_isSaveFailed()) {
        textColor = getTheme()->warning;
        printk("\n\nUnable to update the list of PrometheOS.\n%s", XeniumBanks_getSaveProblem());
    }

#ifndef DEV_FEATURES
    if (mustRestart) {
        restart();
    }
#endif
    FlashFooter();
}

// The flash can be damaged by these. Nothing was changed by the other ones.
static bool isFlashDamaged(FlashErrorcodes error) {
    return error == FlashErrorcodes_FailedErase || error == FlashErrorcodes_FailedProgram || error == FlashErrorcodes_FailedVerify;
}

// NULL if it should never be shown
static const char* getErrorText(FlashErrorcodes error) {
    switch (error) {
    case FlashErrorcodes_UserAbort:
        return "Flashing aborted.";
    case FlashErrorcodes_MD5Mismatch:
        return "MD5 mismatch.";
    case FlashErrorcodes_InvalidUpdateFile:
        return "Invalid XBlast OS update file.";
    case FlashErrorcodes_UnknownFlash:
        return "Unknown flash device.\nWrite-Protect is enabled?";
    case FlashErrorcodes_WriteProtect:
        return "Cannot write to device.";
    case FlashErrorcodes_FileSizeError:
        return "File size error.";
    case FlashErrorcodes_FailedErase:
        return "Erasing failed, please reflash.";
    case FlashErrorcodes_FailedProgram:
        return "Programming failed, please reflash.";
    case FlashErrorcodes_FailedVerify:
        return "Verification failed, please reflash.";
    case FlashErrorcodes_FlashContentError:
        return "Active flash bank does not contain XBlast OS image.\nNot saving.";
    case FlashErrorcodes_BankSwitchFailed:
        return "Cannot switch TSOP banks. Nothing was flashed.";
    default:
        return NULL;
    }
}

static void showError(FlashErrorcodes error) {
    const char* text = getErrorText(error);

    debugSPIPrint(DEBUG_FLASH_UI, "!!Flash update sequence error!! errorCode=%u\n", error);
    UiHeader(isErasing ? "Erasing failed..." : "Flashing failed...");
    textColor = getTheme()->text;
    printk("\n");

    if (text == NULL || isFlashDamaged(error) || error == FlashErrorcodes_FlashContentError) {
        printErrorMark();
    } else {
        printWarningMark();
    }

    if (text == NULL) {
        printk("\nUnknown error! Congrats, you're not supposed to be here. code = %d\n", error);
    } else {
        printk("\n%s", text);
    }
    if (isFlashDamaged(error) && flashDevice.problem[0] != '\0') { // What the chip reported
        printk("\n%s", flashDevice.problem);
    }

    FlashFooter();
}

// Until the job that was just started is over. Shows the progress and the result.
static void runFlashJob(void) {
    FlashProgress progress        = Flash_getProgress();
    uint8_t       previousPercent = 0;

    if (isJobRunning(progress)) { // Otherwise it couldn't start
        showWarning();
    }
    while (isJobRunning(progress)) {
        progress = doNextStep();
        if (isJobRunning(progress) && progress.progressInPercent != previousPercent) {
            previousPercent = progress.progressInPercent;
            drawFlashProgress(progress);
        }
    }

    if (progress.currentFlashOp == FlashOp_Completed) {
        showSuccess();
    } else {
        showError(progress.flashErrorCode);
    }
    Flash_freeFlashFSM();
    switchOSBank(FlashBank_OSBank);
}

static bool isBootBankErased(FlashBank erasedBank, uint8_t bootBank) {
    return erasedBank == bootBank || Xenium_isSharing(erasedBank, bootBank);
}

void EraseUserBank(FlashBank bank) {
    const XeniumBank* xeniumBank = getXeniumBank(bank);
    char              question[300];

    if (Flash_getProgress().currentFlashOp != FlashOp_Idle || Flash_canEraseBank(bank) == false) {
        return;
    }

    if (xeniumBank != NULL) {
        sprintf(question, "Erase %s?", xeniumBank->name);
    } else {
        strcpy(question, bank == FlashBank_512Bank ? "Erase bank0(512KB)?" : "Erase bank1(256KB)?");
    }

    for (int i = 0; i < XENIUM_BANK_COUNT; i++) {
        if (xeniumBanks[i].bank != bank && Xenium_isSharing(xeniumBanks[i].bank, bank) && XeniumBanks_hasBIOS(xeniumBanks[i].bank)) {
            sprintf(&question[strlen(question)], "\n\2Also erases %s!", xeniumBanks[i].name);
        }
    }

    if (isBootBankErased(bank, LPCmodSettings.OSsettings.activeBank)) {
        sprintf(&question[strlen(question)], "\n\2Power button boot uses it!");
    }

    if (isBootBankErased(bank, LPCmodSettings.OSsettings.altBank)) {
        sprintf(&question[strlen(question)], "\n\2Eject button boot uses it!");
    }

    if (ConfirmDialog(question)) {
        mustRestart = false;
        isErasing   = true;
        switchOSBank(bank); // Goes back to the OS bank once done
        Flash_eraseUserBank(bank);
        runFlashJob();
        isErasing = false;
    }
}

static void printLabel(const char* label) {
    textColor = getTheme()->dimText;
    printk("\n%s : ", label);
    textColor = getTheme()->value;
}

void BootShowFlashDevice(void) {
    if (Flash_ReadDeviceInfo() == false) {
        textColor = getTheme()->dimText;
        printk("\nNo valid Flash device Detected");
        return;
    }

    printLabel("Manufacturer ID");
    printk("%02X", flashDevice.type.manufacturerId);
    printLabel("Device ID");
    printk("%02X", flashDevice.type.deviceId);
    printLabel("Name");
    printk("%s", flashDevice.type.name);
    printLabel("Total size");
    printk("%u KB", flashDevice.type.size / 1024);
}

#ifdef DEV_FEATURES
static void printDriverState(void) {
    printk("\n\nBiosBufferSize : %u", getBiosBufferSize());
    printk("\nStartingOffset : %u", getStartingOffset());
    printk("\nCurrentAddr : %u", getCurrentAddr());
    printk("\nEraseSequenceMethod : %u", getEraseSequenceMethod());
    printk("\nEraseTries : %u", getEraseTries());
    UIFooter();
}
#endif

static void showSettingsStep(FlashOp step) {
    if (step == FlashOp_EraseInProgress) {
        printk("\n\nErasing\n");
    } else if (step == FlashOp_WriteInProgress) {
        printk("\n\nWriting\n");
    } else if (step == FlashOp_VerifyInProgress) {
        printk("\n\nVerifying\n");
    }
}

// Same as runFlashJob(). Returns false if the console shouldn't be restarted or turned off now.
static bool runSettingsJob(void) {
    FlashProgress progress    = Flash_getProgress();
    FlashProgress previous    = progress;
    bool          canContinue = true;

    BootVideoClearScreen(0, 0xffff);
    printk("\n\nSaving Settings to flash.");
    printk("\nDo not manually power off your Xbox.");
    printk("\n\n");

    while (isJobRunning(progress)) {
        progress = doNextStep();
        if (progress.progressInPercent != previous.progressInPercent) {
            printk(".");
        }
        if (progress.currentFlashOp != previous.currentFlashOp) {
            showSettingsStep(progress.currentFlashOp);
        }
        previous = progress;
    }

#ifdef DEV_FEATURES
    printDriverState();
#endif
    if (progress.currentFlashOp == FlashOp_Error) {
        printk("\n\n\n\n\n\2Save Settings to flash failed...\n\2\n");
        showError(progress.flashErrorCode);
        // Never with a damaged flash, the console may not start again
        canContinue = isFlashDamaged(progress.flashErrorCode) == false && ConfirmDialog("Settings not saved.\n\2Continue anyway?");
    }
    Flash_freeFlashFSM();
    return canContinue;
}

bool SaveXBlastOSSettings(void) {
    if (memcmp(&LPCmodSettings, &LPCmodSettingsOrigFromFlash, sizeof(_LPCmodSettings)) == 0) {
        debugSPIPrint(DEBUG_FLASH_UI, "No setting changed since last boot. Skipping save to flash.\n");
        return true;
    }

    if (isXBlastOnTSOP()) {
        debugSPIPrint(DEBUG_FLASH_UI, "XBlast detected but running from TSOP. Can't save to LPC flash.\n");
        return true;
    }

    if (isXenium() && areSettingsInFlash() == false) {
        debugSPIPrint(DEBUG_FLASH_UI, "No settings in the user banks of the Xenium, or in the bank of another BIOS.\n");
        return true;
    }

    if (isXBlastCompatible() == false && isXBE()) {
        debugSPIPrint(DEBUG_FLASH_UI, "No XBlast HW detected.Came from XBE. Assume no flash to same to.\n");
        return true;
    }

    switchOSBank(FlashBank_OSBank);
    Flash_SaveXBlastOSSettings();
    return runSettingsJob();
}

// Shows what's wrong with it. The user can still flash it. Returns false if they don't.
static bool isBiosAccepted(const uint8_t* data) {
    bool isValid = true;

    printk("\n\n\n\n");
    if ((data[0] & 1) == 0) {
        printk("\nERROR: This BIOS will not work on a TSOP chip!");
        isValid = false;
    }
    if ((data[0] & 0xFE) == 0) {
        printk("\nERROR: This BIOS has an invalid MCPX init table pointer!");
        isValid = false;
    }
    if (data[3] != 0xFF) {
        printk("\nERROR: This BIOS has an invalid MCPX init table pointer (2)!");
        isValid = false;
    }
    if (isValid) {
        return true;
    }

    printk("\n");
    printk("\nFirst 16 bytes of the BIOS image:");
    for (int i = 0; i < 16; i++) {
        if ((i % 8) == 0) {
            printk("\n");
        }
        printk("%02X ", data[i]);
    }

    printk("\n");
    printk("\nPress X, Y, and A to ignore and continue (NOT RECOMMENDED).");
    printk("\nPress B to quit (keyboard: Esc).");
    while (true) {
        runBackgroundTasks();
        if (isAHeld() && isXHeld() && isYHeld()) {
            return true;
        }
        if (isCancelPressed()) {
            break;
        }
    }
    return false;
}

// The jobs below are only started if the user agrees. Otherwise it's an error, that runFlashJob() shows.

static void flashOS(const uint8_t* data, uint32_t size, FlashBank bank) {
    switchOSBank(bank); // Goes back to the OS bank once done
    if (Flash_XBlastOSBankFlash(data, size, bank, false).flashErrorCode == FlashErrorcodes_DowngradeWarning) {
        if (ConfirmDialog("Downgrade XBlast OS version?")) {
            Flash_freeFlashFSM();
            switchOSBank(bank);
            Flash_XBlastOSBankFlash(data, size, bank, true);
        } else {
            Flash_forceUserAbort();
        }
    }
}

static void startOSUpdate(const uint8_t* data, uint32_t size, bool askConfirm) {
    if (askConfirm && ConfirmDialog("Confirm update XBlast OS?") == false) {
        Flash_forceUserAbort();
        return;
    }
    mustRestart = true;
    flashOS(data, size, FlashBank_OSBank);
}

// The main or recovery bank of a Xenium. Always ask, the console needs one of them to start.
static void startSystemBankFlash(const uint8_t* data, uint32_t size) {
    char* question = "Flash XBlast OS to the main bank?\n\2It will start instead of\n\2XeniumOS or PrometheOS!";

    if (currentFlashBank == FlashBank_XeniumRecovery) {
        question = "Flash XBlast OS to the recovery bank?\n\2XeniumOS or PrometheOS also use it\n\2and may stop working!";
    }
    if (ConfirmDialog(question) == false) {
        Flash_forceUserAbort();
        return;
    }
    flashOS(data, size, currentFlashBank);
}

static void startUserBankFlash(const uint8_t* data, uint32_t size, bool askConfirm) {
    const XeniumBank* xeniumBank   = getXeniumBank(currentFlashBank);
    char              question[40] = "Confirm flash bank?"; // Shouldn't happen

    if (currentFlashBank == FlashBank_512Bank) {
        strcpy(question, "Confirm flash bank0(512KB)?");
    } else if (currentFlashBank == FlashBank_256Bank) {
        strcpy(question, "Confirm flash bank1(256KB)?");
    } else if (currentFlashBank == FlashBank_SplitTSOP0Bank) {
        strcpy(question, "Confirm TSOP bank0(512KB)?");
    } else if (currentFlashBank == FlashBank_SplitTSOP1Bank) {
        strcpy(question, "Confirm TSOP bank1(512KB)?");
    } else if (currentFlashBank == FlashBank_FullTSOPBank) {
        strcpy(question, "Confirm TSOP (whole)?");
    } else if (xeniumBank != NULL) {
        sprintf(question, "Confirm flash %s?", xeniumBank->name);
    }

    if (askConfirm && ConfirmDialog(question) == false) {
        Flash_forceUserAbort();
        return;
    }
    switchOSBank(currentFlashBank); // Goes back to the OS bank once done
    Flash_XBlastUserBankFlash(data, size, currentFlashBank);
}

// Running from TSOP with a XBlast mod installed. Always ask for confirmation.
static void startTSOPFlash(const uint8_t* data, uint32_t size) {
    FlashBank target   = FlashBank_FullTSOPBank;
    char*     question = "Confirm TSOP (whole)?";
    bool      verified = true;

    if (LPCmodSettings.OSsettings.TSOPcontrol) {
        target = currentFlashBank;

        printk("\nChecking TSOP banks...");
        FlashErrorcodes result = Flash_checkTSOPBanks(target, &verified);
        if (result != FlashErrorcodes_NoError) {
            Flash_forceError(result);
            return;
        }

        question = (target == FlashBank_SplitTSOP0Bank) ? "Confirm TSOP bank0(512KB)?" : "Confirm TSOP bank1(512KB)?";
    } else {
        LPCMod_ReadIO();
        if (GenPurposeIOs.A19BufEn) {
            setTSOPBootBank(FlashBank_FullTSOPBank); // Still split from boot. Release it to reach the whole chip.
        }
    }

    if ((verified || ConfirmDialog("Both TSOP banks are the same.\n\2Can't check bank switching.\n\2BIOS in use may be replaced!")) &&
        ConfirmDialog(question)) {
        mustRestart = true;
        if (target == FlashBank_FullTSOPBank) {
            switchOSBank(FlashBank_OSBank);
        } else {
            driveTSOPBank(target);
        }
        Flash_XBlastUserBankFlash(data, size, target);
    } else {
        Flash_forceUserAbort();
    }
}

// No XBlast mod. This can be the TSOP. Always ask, a failed flash could leave the console unable to boot.
static void startActiveBankFlash(const uint8_t* data, uint32_t size) {
    if (ConfirmDialog("Confirm flash active bank?") == false) {
        Flash_forceUserAbort();
        return;
    }
    mustRestart = true;
    Flash_SimpleBIOSBankFlash(data, size);
}

void FlashFileFromBuffer(uint8_t* fileBuf, uint32_t fileSize, bool askConfirm) {
    debugSPIPrint(DEBUG_FLASH_UI, "New image to flash. size=%u\n", fileSize);
    if (Flash_getProgress().currentFlashOp != FlashOp_Idle) {
        return;
    }

    mustRestart = false;
    if (isBiosAccepted(fileBuf) == false) {
        Flash_forceUserAbort();
    } else if (isXBlastOnLPC() || isXenium()) {
        if (currentFlashBank == FlashBank_OSBank) {
            startOSUpdate(fileBuf, fileSize, askConfirm);
        } else if (Xenium_isSystemBank(currentFlashBank)) {
            startSystemBankFlash(fileBuf, fileSize);
        } else {
            startUserBankFlash(fileBuf, fileSize, askConfirm);
        }
    } else if (isXBlastOnTSOP()) {
        startTSOPFlash(fileBuf, fileSize);
    } else {
        startActiveBankFlash(fileBuf, fileSize);
    }
    runFlashJob();
}
