// SPDX-License-Identifier: GPL-2.0-or-later

#include "FlashMenuActions.h"
#include "BootVideo.h"
#include "FlashDriver.h"
#include "FlashUi.h"
#include "LEDMenuActions.h"
#include "MenuActions.h"
#include "WebServerOps.h"
#include "config.h"
#include "drivers/ethernet/forcedeth.h"
#include "drivers/usb/sys/xpad.h"
#include "lib/misc/backgroundTasks.h"
#include "lib/misc/print.h"
#include "lpcmod_v1.h"
#include "statusMessages.h"
#include "video.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/menu/misc/DumpFile.h"
#include "xblast/menu/misc/FileBrowser.h"
#include "xblast/menu/misc/ProgressBar.h"
#include "xblast/modchip/BootLPCMod.h"
#include "xblast/modchip/ModchipBanks.h"
#include "xblast/modchip/XeniumBanks.h"
#include <stdlib.h>

static bool isBiosSize(const uint32_t size) {
    return size == 256 * 1024 || size == 512 * 1024 || size == 1024 * 1024;
}

static void flashLoadedFile(uint8_t* buffer, const uint32_t size, const char* name) {
#ifdef FLASH
    XeniumBanks_setNextName(name);
    FlashFileFromBuffer(buffer, size, 1); // 1 to display confirmDialog
    XeniumBanks_setNextName(NULL);
#endif
    free(buffer);
}

static const FileBrowserType biosBrowser = {
    .title          = "Flash menu",
    .emptyText      = "No BIOS files or folders.",
    .isMatchingSize = isBiosSize,
    .useFile        = flashLoadedFile,
};

void flashFromHDD(void* unused) {
    browseDriveFiles(&biosBrowser);
}

void flashFromCD(void* cdromId) {
    browseCDFiles(&biosBrowser, *(int*)cdromId);
}

// Make a bank readable. Flash_freeFlashFSM() goes back to the one in use.
static bool switchToBank(const FlashBank bank) {
    if (hasModchipBanks()) {
        if (bank == FlashBank_NoBank) {
            return false; // This value would mute the modchip
        }

        switchOSBank(bank);

    } else if (isXBlastOnTSOP()) {
        LPCMod_ReadIO();
        if (bank != FlashBank_FullTSOPBank || GenPurposeIOs.A19BufEn) {
            // Also finds out which bank to go back to.
            bool verified;
            if (Flash_checkTSOPBanks(bank == FlashBank_FullTSOPBank ? FlashBank_SplitTSOP0Bank : bank, &verified) != FlashErrorcodes_NoError) {
                return false;
            }
            driveTSOPBank(bank);
        }
    }

    return true;
}

// Returns the size of the bank, or 0 if it fails.
static uint32_t readBank(const FlashBank bank, const uint8_t** data) {
    FlashProgress progress;
    uint32_t      size        = 0;
    uint8_t       lastPercent = 0;

    if (Flash_getProgress().currentFlashOp != FlashOp_Idle || switchToBank(bank) == false) {
        return 0;
    }

    progress = Flash_ReadBIOSBank(bank);
    while (progress.currentFlashOp != FlashOp_Completed && progress.currentFlashOp != FlashOp_Error) {
        runBackgroundTasks();
        for (int i = 0; i < 1024; i++) { // Each call reads a single byte at most
            Flash_executeFlashFSM();
        }
        progress = Flash_getProgress();
        if (progress.currentFlashOp == FlashOp_ReadInProgress && progress.progressInPercent != lastPercent) {
            lastPercent = progress.progressInPercent;
            DisplayProgressBar(lastPercent, 100, COLOR_PURPLE);
        }
    }
    if (progress.currentFlashOp == FlashOp_Completed) {
        size = getBiosBuffer(data);
    }

    Flash_freeFlashFSM();
    return size;
}

static const char* getDumpName(const FlashBank bank) {
    switch (bank) {
    case FlashBank_512Bank:
        return "bank0";
    case FlashBank_256Bank:
        return "bank1";
    case FlashBank_OSBank:
        return isXenium() ? "xblast" : "bank2";
    case FlashBank_FullTSOPBank:
        return "tsop";
    case FlashBank_SplitTSOP0Bank:
        return "tsop0";
    case FlashBank_SplitTSOP1Bank:
        return "tsop1";
    case FlashBank_Xenium256Bank1:
        return "256_1";
    case FlashBank_Xenium256Bank2:
        return "256_2";
    case FlashBank_Xenium256Bank3:
        return "256_3";
    case FlashBank_Xenium256Bank4:
        return "256_4";
    case FlashBank_Xenium512Bank1:
        return "512_1";
    case FlashBank_Xenium512Bank2:
        return "512_2";
    case FlashBank_Xenium1MBBank:
        return "1mb";
    case FlashBank_XeniumMain:
        return "main";
    case FlashBank_XeniumRecovery:
        return "recovery";
    default:
        return "bios";
    }
}

void dumpBank(void* bank) {
    const FlashBank source = *(FlashBank*)bank;
    const uint8_t*  data;
    uint32_t        size;

    busyLED();
    UiHeader("Dump BIOS");
    textColor = getTheme()->dimText;
    printk("\nReading flash...");
    size = readBank(source, &data);
    initialSetLED(LPCmodSettings.OSsettings.LEDColor);

    if (size != 0) {
        saveDump("bios", getDumpName(source), data, size);
    } else {
        UiHeader("Error");
        printk("\nUnable to read this bank.");
        UIFooter();
    }
}

void eraseBank(void* bank) {
#ifdef FLASH
    EraseUserBank(*(FlashBank*)bank);
#endif
}

// Until the user leaves, or a file was uploaded and used
static void runServer(const WebServerOps operation) {
    BootVideoClearScreen(0, 0xffff);
    printk("\n\nStarting network interface.");
    textColor = getTheme()->dimText;

    if (eth_start()) {
        printSuccessMark();
        debugSPIPrint(DEBUG_GENERAL_UI, "Starting network service\n");
        startNetFlash(operation);
        while (true) {
            runBackgroundTasks();
            if (netflashPostProcess()) {
                debugSPIPrint(DEBUG_GENERAL_UI, "Killing network service\n");
                break;
            }
        }

    } else {
        printk("\n\nStarting network interface failed.\nPress B or Back to return (keyboard: Esc).");
        while (isCancelPressed() == false) {
            runBackgroundTasks();
        }
    }
}

void enableNetflash(void* flashType) {
#ifdef FLASH
    runServer(*(WebServerOps*)flashType);
#endif
}

void openFTPServer(void* unused) {
    runServer(WebServerOps_FTP);
}

void FlashFooter(void) {
    UIFooter();
    initialSetLED(LPCmodSettings.OSsettings.LEDColor);
}
