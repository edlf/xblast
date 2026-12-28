/*
 * FlashUi.c
 *
 *  Created on: Dec 12, 2016
 *      Author: cromwelldev
 */

#include "FlashUi.h"
#include "FlashDriver.h"
#include "FlashMenuActions.h"
#include "Gentoox.h"
#include "boot.h"
#include "cromwell.h"
#include "i2c.h"
#include "include/lpcmod_v1.h"
#include "lib/LPCMod/BootLPCMod.h"
#include "lib/LPCMod/Xenium.h"
#include "lib/LPCMod/XeniumBanks.h"
#include "lib/cromwell/cromSystem.h"
#include "md5.h"
#include "memory_layout.h"
#include "menu/misc/ConfirmDialog.h"
#include "menu/misc/ProgressBar.h"
#include "string.h"
#include "video.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/settings/xblastSettingsChangeTracker.h"
#ifdef DEV_FEATURES
#include "MenuActions.h"
#endif

static void          BootFlashUserInterface(FlashOp ee, unsigned int dwPos, unsigned int dwExtent);
static void          setBiosJob(const unsigned char *data, unsigned int size, bool askConfirm);
static void          setTSOPJob(const unsigned char *data, unsigned int size);
static bool          FlashPrintResult(void);
static void          blockExecuteFlashJob(void);
static bool          executeFlashDriverUI(void);

static bool          mustRestart     = false;
static bool          isErasing       = false; // Instead of flashing
static unsigned char previousPercent = 0;

// Selects which function should be called for flashing.
void                 FlashFileFromBuffer(unsigned char *fileBuf, unsigned int fileSize, bool askConfirm) {
    debugSPIPrint(DEBUG_FLASH_UI, "New image to flash. size=%u\n", fileSize);

    if (Flash_getProgress().currentFlashOp == FlashOp_Idle) {
        setBiosJob(fileBuf, fileSize, askConfirm);
    }

    blockExecuteFlashJob();
}

static bool isBootBankErased(FlashBank erasedBank, unsigned char bootBank) {
    return erasedBank == bootBank || Xenium_isSharing(erasedBank, bootBank);
}

void EraseUserBank(FlashBank bank) {
    const XeniumBank *xeniumBank = getXeniumBank(bank);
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

    if (ConfirmDialog(question, 1)) {
        return;
    }

    mustRestart = false;
    isErasing   = true;
    switchOSBank(bank); // Goes back to the OS bank once done
    Flash_eraseUserBank(bank);
    blockExecuteFlashJob();
    isErasing = false;
}


// callback to show progress
static void BootFlashUserInterface(FlashOp ee, unsigned int dwPos, unsigned int dwExtent) {
    if (ee == FlashOp_EraseInProgress) {
        DisplayProgressBar(dwPos, dwExtent, 0xffffff00);
    } else if (ee == FlashOp_WriteInProgress) {
        DisplayProgressBar(dwPos, dwExtent, 0xff00ff00);
    } else if (ee == FlashOp_VerifyInProgress) {
        DisplayProgressBar(dwPos, dwExtent, 0xffff00ff);
    } else if (ee == FlashOp_ReadInProgress) {
        DisplayProgressBar(dwPos, dwExtent, 0xffff00ff);
    }
}

void BootShowFlashDevice(void) {
    const OBJECT_FLASH *of = NULL;

    FlashProgress       progress;
    progress = Flash_getProgress();

    if (progress.currentFlashOp != FlashOp_Idle) {
        VIDEO_ATTR = 0xffc8c8c8;
        printk("\n           Flash is unavailable.");
    }

    progress = Flash_ReadDeviceInfo(&of);

    if (progress.currentFlashOp == FlashOp_Error) {
        VIDEO_ATTR = 0xffc8c8c8;
        printk("\n           No valid Flash device Detected!!!");
        return;
    }


    VIDEO_ATTR = 0xffc8c8c8;
    printk("\n           Manufacturer ID : ");
    VIDEO_ATTR = 0xffc8c800;
    printk("%02X", of->flashType.m_bManufacturerId);
    VIDEO_ATTR = 0xffc8c8c8;
    printk("\n           Device ID : ");
    VIDEO_ATTR = 0xffc8c800;
    printk("%02X", of->flashType.m_bDeviceId);
    VIDEO_ATTR = 0xffc8c8c8;
    printk("\n           Name : ");
    VIDEO_ATTR = 0xffc8c800;
    printk("%s", of->flashType.m_szFlashDescription);
    VIDEO_ATTR = 0xffc8c8c8;
    printk("\n           Total size : ");
    VIDEO_ATTR = 0xffc8c800;
    printk("%u KB", of->flashType.m_dwLengthInBytes / 1024);

    return;
}

static bool FlashPrintResult(void) {
    bool isError    = false;
    bool isCritical = false;
    char string[100];

    BootVideoClearScreen(&jpegBackdrop, 0, 0xffff);
    VIDEO_ATTR          = 0xffef37;

    FlashErrorcodes res = Flash_getProgress().flashErrorCode;

    if (res == FlashErrorcodes_NoError) {
        printk("\n           \2%s success...\n\2\n\n\n", isErasing ? "Erasing" : "Flashing");
        VIDEO_ATTR = 0xffffff;
        printk("           ");
        cromwellSuccess();
        printk("\n           %s successful!!!", isErasing ? "Erasing" : "Flashing");

#ifndef DEV_FEATURES
        if (mustRestart == true) // Only restart if there were no errors
        {
            debugSPIPrint(DEBUG_FLASH_UI, "Flash update sequence restart system\n");
            // Set LED to oxox.
            inputLED();
            Flash_freeFlashFSM();
            I2CRebootSlow();
            while (1)
                ;
        }
#endif
    } else {
        printk("\n           \2%s failed...\n\2\n\n\n", isErasing ? "Erasing" : "Flashing");
        VIDEO_ATTR = 0xffffff;
        switch (res) {
        case FlashErrorcodes_UserAbort:
            strcpy(string, "Flashing aborted.");
            break;
        case FlashErrorcodes_MD5Mismatch:
            strcpy(string, "MD5 mismatch.");
            break;
        case FlashErrorcodes_InvalidUpdateFile:
            strcpy(string, "Invalid XBlast OS update file.");
            break;
        case FlashErrorcodes_UnknownFlash:
            strcpy(string, "Unknown flash device.\n           Write-Protect is enabled?");
            break;
        case FlashErrorcodes_WriteProtect:
            strcpy(string, "Cannot write to device.");
            break;
        case FlashErrorcodes_FileSizeError:
            strcpy(string, "File size error.");
            break;
        case FlashErrorcodes_FailedErase:
            strcpy(string, "Erasing failed, please reflash.");
            isError    = true;
            isCritical = true;
            break;
        case FlashErrorcodes_FailedProgram:
            strcpy(string, "Programming failed, please reflash.");
            isError    = true;
            isCritical = true;
            break;
        case FlashErrorcodes_FailedVerify:
            strcpy(string, "Verification failed, please reflash.");
            isError    = true;
            isCritical = true;
            break;
        case FlashErrorcodes_FlashContentError:
            strcpy(string, "Active flash bank does not contain XBlast OS image.\n           Not saving.");
            isError = true;
            break;
        case FlashErrorcodes_BankSwitchFailed:
            strcpy(string, "Cannot switch TSOP banks. Nothing was flashed.");
            break;
        case FlashErrorcodes_UndefinedError:
        default:
            sprintf(string, "Unknown error! Congrats, you're not supposed to be here. code = %d\n", res);
            isError = true;
            break;
        }

        printk("           ");
        if (isError == true) {
            cromwellError();
        } else {
            cromwellWarning();
        }
        printk("\n           %s", string);
        if (isCritical && flashDevice.m_szAdditionalErrorInfo[0] != '\0') { // What the chip reported
            printk("\n           %s", flashDevice.m_szAdditionalErrorInfo);
        }
    }

    FlashFooter();

    return isCritical;
}

bool SaveXBlastOSSettings(void) {
    bool resultSuccess = false;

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

    FlashProgress flashProgress = Flash_SaveXBlastOSSettings();

    while (cromwellLoop()) {
        flashProgress = Flash_getProgress();

        if (flashProgress.currentFlashOp == FlashOp_Idle) {
            break;
        }
        resultSuccess = executeFlashDriverUI();
        Flash_executeFlashFSM();
    }

    return resultSuccess;
}

static void setBiosJob(const unsigned char *data, unsigned int size, bool askConfirm) {
    FlashProgress flashProgress;
    flashProgress.flashErrorCode = FlashErrorcodes_UserAbort;
    flashProgress.currentFlashOp = FlashOp_Error;
    char *stringTemp;
    char  xeniumQuestion[40];

    mustRestart = false;

    // Check bios data for obvious issues
    bool pass   = true;
    printk("\n\n\n\n");
    if ((data[0] & 1) == 0) {
        printk("\n               ERROR: This BIOS will not work on a TSOP chip!");
        pass = false;
    }
    if ((data[0] & 0xFE) == 0) {
        printk("\n               ERROR: This BIOS has an invalid MCPX init table pointer!");
        pass = false;
    }
    if (data[3] != 0xFF) {
        printk("\n               ERROR: This BIOS has an invalid MCPX init table pointer (2)!");
        pass = false;
    }
    if (pass == false) {
        printk("\n");
        printk("\n               First 16 bytes of the BIOS image:");
        for (int i = 0; i < 16; i++) {
            if ((i % 8) == 0) {
                printk("\n               ");
            }
            printk("%02X ", data[i]);
        }

        printk("\n");
        printk("\n               Press X, Y, and A to ignore and continue (NOT RECOMMENDED).");
        printk("\n               Press B to quit (keyboard: Esc).");
        while (cromwellLoop()) {
            if (XPAD_current[0].keys[0] /*A key*/ && XPAD_current[0].keys[2] /*X key*/ && XPAD_current[0].keys[3] /*Y key*/) {
                break; // Continue with flashing
            }
            if (risefall_xpad_BUTTON(TRIGGER_XPAD_KEY_B) == 1 || risefall_xpad_STATE(XPAD_STATE_BACK) == 1) {
                Flash_forceUserAbort();
                return;
            }
        }
    }

    if (isXBlastOnLPC() || isXenium()) {
        const XeniumBank *xeniumBank = getXeniumBank(currentFlashBank);

        if (currentFlashBank == FlashBank_OSBank) {
            if (askConfirm == false || ConfirmDialog("Confirm update XBlast OS?", 1) == false) {
                flashProgress = Flash_XBlastOSBankFlash(data, size, 0, false);

                if (flashProgress.flashErrorCode == FlashErrorcodes_DowngradeWarning) {
                    if (ConfirmDialog("Downgrade XBlast OS version?", 1) == false) {
                        Flash_freeFlashFSM();
                        flashProgress = Flash_XBlastOSBankFlash(data, size, 0, true);
                    } else {
                        Flash_forceUserAbort();
                    }
                }

                if (flashProgress.currentFlashOp == FlashOp_PendingOp) {
                    mustRestart = true;
                }
            } else {
                Flash_forceUserAbort();
            }
        } else {
            if (currentFlashBank == FlashBank_512Bank) {
                stringTemp = "Confirm flash bank0(512KB)?";
            } else if (currentFlashBank == FlashBank_256Bank) {
                stringTemp = "Confirm flash bank1(256KB)?";
            } else if (currentFlashBank == FlashBank_SplitTSOP0Bank) {
                stringTemp = "Confirm TSOP bank0(512KB)?";
            } else if (currentFlashBank == FlashBank_SplitTSOP1Bank) {
                stringTemp = "Confirm TSOP bank1(512KB)?";
            } else if (currentFlashBank == FlashBank_FullTSOPBank) {
                stringTemp = "Confirm TSOP (whole)?";
            } else if (xeniumBank != NULL) {
                sprintf(xeniumQuestion, "Confirm flash %s?", xeniumBank->name);
                stringTemp = xeniumQuestion;
            }
            // The case below shouldn't happen.
            else {
                stringTemp = "Confirm flash bank?";
            }

            if (askConfirm == false || ConfirmDialog(stringTemp, 1) == false) {
                switchOSBank(currentFlashBank); // Goes back to the OS bank once done
                flashProgress = Flash_XBlastUserBankFlash(data, size, 0, currentFlashBank);
            } else {
                Flash_forceUserAbort();
            }
        }
    } else if (isXBlastOnTSOP()) {
        setTSOPJob(data, size);
    } else // If no XBlast mod
    {
        // This can be the TSOP. Always ask, a failed flash could leave the console unable to boot.
        if (ConfirmDialog("Confirm flash active bank?", 1) == false) {
            mustRestart   = true;
            flashProgress = Flash_SimpleBIOSBankFlash(data, size, 0);
        } else {
            Flash_forceUserAbort();
        }
    }
}

// Running from TSOP with a XBlast mod installed. Always ask for confirmation.
static void setTSOPJob(const unsigned char *data, unsigned int size) {
    FlashBank target   = FlashBank_FullTSOPBank;
    char     *question = "Confirm TSOP (whole)?";

    if (LPCmodSettings.OSsettings.TSOPcontrol) {
        bool verified;
        target = currentFlashBank;

        printk("\n               Checking TSOP banks...");
        FlashErrorcodes result = Flash_checkTSOPBanks(target, &verified);
        if (result != FlashErrorcodes_NoError) {
            Flash_forceError(result);
            return;
        }

        if (verified == false && ConfirmDialog("Both TSOP banks are the same.\n\2Can't check bank switching.\n\2BIOS in use may be replaced!", 1)) {
            Flash_forceUserAbort();
            return;
        }
        question = (target == FlashBank_SplitTSOP0Bank) ? "Confirm TSOP bank0(512KB)?" : "Confirm TSOP bank1(512KB)?";
    } else {
        LPCMod_ReadIO(NULL);
        if (GenPurposeIOs.A19BufEn) {
            setTSOPBootBank(FlashBank_FullTSOPBank); // Still split from boot. Release it to reach the whole chip.
        }
    }

    if (ConfirmDialog(question, 1)) {
        Flash_forceUserAbort();
        return;
    }

    mustRestart = true;
    if (target == FlashBank_FullTSOPBank) {
        switchOSBank(FlashBank_OSBank);
    } else {
        driveTSOPBank(target);
    }
    Flash_XBlastUserBankFlash(data, size, 0, target);
}

static void blockExecuteFlashJob(void) {
    FlashProgress flashProgress = Flash_getProgress();

    while (cromwellLoop()) {
        flashProgress = Flash_getProgress();

        if (flashProgress.currentFlashOp == FlashOp_Idle) {
            break;
        }

        executeFlashDriverUI();
        Flash_executeFlashFSM();
    }

    switchOSBank(FlashBank_OSBank);
}

static bool executeFlashDriverUI(void) {
    bool          resultSuccess = true;
    FlashProgress flashProgress = Flash_getProgress();

    switch (flashProgress.currentFlashTask) {
    case FlashTask_WriteBios:
        if (flashProgress.currentFlashOp == FlashOp_PendingOp) {
            debugSPIPrint(DEBUG_FLASH_UI, "Flash update sequence pending op\n");
            VIDEO_ATTR = 0xffef37;

            if (mustRestart) {
                printk("\n           \2%s\n\2\n", (isXBlastOnLPC() || isXenium()) ? "Updating XBlast OS..." : "Updating flash bank...");
                VIDEO_ATTR = 0xffffff;
                printk("\n\n\n           WARNING!\n");
                printk("           Do not turn off your console during this process!\n");
                printk("           Your console should automatically reboot when this\n");
                printk("           is done.  However, if it does not, please manually\n");
                printk("           do so by pressing the power button once the LED has\n");
                printk("           turned flashing amber (oxox)\n");
            } else {
                printk("\n           \2%s\n\2\n", isErasing ? "Erasing bank..." : "Updating BIOS bank...");
                VIDEO_ATTR = 0xffffff;
                printk("\n\n\n           WARNING!\n");
                printk("           Do not turn off your console during this process!\n");
            }
        } else if (flashProgress.currentFlashOp == FlashOp_Completed) {
            debugSPIPrint(DEBUG_FLASH_UI, "Flash update sequence completed\n");
            FlashPrintResult();
            Flash_freeFlashFSM();
        } else if (flashProgress.currentFlashOp == FlashOp_Error) {
            debugSPIPrint(DEBUG_FLASH_UI, "!!Flash update sequence error!! errorCode=%u\n", flashProgress.flashErrorCode);
            FlashPrintResult();
            Flash_freeFlashFSM();
        } else {
            if (previousPercent != flashProgress.progressInPercent) {
                previousPercent = flashProgress.progressInPercent;
                BootFlashUserInterface(flashProgress.currentFlashOp, flashProgress.progressInPercent, 100);
            }
        }
        break;
    case FlashTask_WriteSettings: {
        static char    previousPercent = -1;
        static FlashOp previousFlashOp = FlashOp_PendingOp;

        if (previousPercent == -1) {
            BootVideoClearScreen(&jpegBackdrop, 0, 0xffff);
            printk("\n\n           Saving Settings to flash.");
            printk("\n           Do not manually power off your Xbox.");
            printk("\n\n           ");
            previousPercent = 0;
        }
        if (previousPercent != flashProgress.progressInPercent) {
            previousPercent = flashProgress.progressInPercent;
            printk(".");
        }

        if (previousFlashOp != flashProgress.currentFlashOp) {
            previousFlashOp = flashProgress.currentFlashOp;
            switch (flashProgress.currentFlashOp) {
            case FlashOp_EraseInProgress:
                printk("\n\n           Erasing\n           ");
                break;
            case FlashOp_WriteInProgress:
                printk("\n\n           Writing\n           ");
                break;
            case FlashOp_VerifyInProgress:
                printk("\n\n           Verifying\n           ");
                break;
            default:
                break;
            }
        }

        if (flashProgress.currentFlashOp == FlashOp_Completed) {
#ifdef DEV_FEATURES
            printk("\n\n\n          BiosBufferSize : %u", getBiosBufferSize());
            printk("\n          StartingOffset : %u", getStartingOffset());
            printk("\n          CurrentAddr : %u", getCurrentAddr());
            printk("\n          EraseSequenceMethod : %u", getEraseSequenceMethod());
            printk("\n          FirstEraseTry : %u", getFirstEraseTry());
            UIFooter();
#endif
            Flash_freeFlashFSM();
        } else if (flashProgress.currentFlashOp == FlashOp_Error) {
#ifdef DEV_FEATURES
            printk("\n\n          BiosBufferSize : %u", getBiosBufferSize());
            printk("\n          StartingOffset : %u", getStartingOffset());
            printk("\n          CurrentAddr : %u", getCurrentAddr());
            printk("\n          EraseSequenceMethod : %u", getEraseSequenceMethod());
            printk("\n          FirstEraseTry : %u", getFirstEraseTry());
            UIFooter();
#endif
            printk("\n\n\n\n\n           \2Save Settings to flash failed...\n\2\n");
            VIDEO_ATTR    = 0xffffff;
            resultSuccess = FlashPrintResult() == false;

            if (resultSuccess) {
                if (ConfirmDialog("Settings not saved.\n\2Continue anyway?", 1)) {
                    resultSuccess = false; // Do not continue
                }
            }
            Flash_freeFlashFSM();
        }
    } break;
    default:
        break;
    }

    return resultSuccess;
}
