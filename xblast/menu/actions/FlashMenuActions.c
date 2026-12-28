/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/
#include "FlashMenuActions.h"
#include "BootVideo.h"
#include "FlashDriver.h"
#include "FlashUi.h"
#include "LEDMenuActions.h"
#include "MenuActions.h"
#include "WebServerOps.h"
#include "config.h"
#include "drivers/usb/sys/xpad.h"
#include "lib/cromwell/cromString.h"
#include "lib/cromwell/cromSystem.h"
#include "lpcmod_v1.h"
#include "statusMessages.h"
#include "video.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/menu/misc/DumpFile.h"
#include "xblast/menu/misc/FileBrowser.h"
#include "xblast/menu/misc/ProgressBar.h"
#include "xblast/modchip/BootLPCMod.h"
#include <stdlib.h>

extern int  eth_start(void);

static bool isBiosSize(const uint32_t size) {
    return size == 256 * 1024 || size == 512 * 1024 || size == 1024 * 1024;
}

static void flashLoadedFile(unsigned char *buffer, const uint32_t size) {
#ifdef FLASH
    FlashFileFromBuffer(buffer, size, 1); // 1 to display confirmDialog
#endif
    free(buffer);
}

static const FileBrowserType biosBrowser = {
    .title          = "Flash menu",
    .emptyText      = "No BIOS files or folders.",
    .isMatchingSize = isBiosSize,
    .useFile        = flashLoadedFile,
};

void flashFromHDD(void *unused) {
    browseDriveFiles(&biosBrowser);
}

void flashFromCD(void *cdromId) {
    browseCDFiles(&biosBrowser, *(int *)cdromId);
}

// Make a bank readable. Flash_freeFlashFSM() goes back to the one in use.
static bool switchToBank(const FlashBank bank) {
    if (isXBlastOnLPC() || isXenium()) {
        if (bank == FlashBank_NoBank) {
            return false; // This value would mute the modchip
        }
        switchOSBank(bank);
    } else if (isXBlastOnTSOP()) {
        LPCMod_ReadIO(NULL);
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
static unsigned int readBank(const FlashBank bank, const unsigned char **data) {
    FlashProgress progress;
    unsigned int  size        = 0;
    unsigned char lastPercent = 0;

    if (Flash_getProgress().currentFlashOp != FlashOp_Idle || switchToBank(bank) == false) {
        return 0;
    }

    progress = Flash_ReadBIOSBank(bank);
    while (progress.currentFlashOp != FlashOp_Completed && progress.currentFlashOp != FlashOp_Error) {
        cromwellLoop();
        for (int i = 0; i < 1024; i++) { // Each call reads a single byte at most
            Flash_executeFlashFSM();
        }
        progress = Flash_getProgress();
        if (progress.currentFlashOp == FlashOp_ReadInProgress && progress.progressInPercent != lastPercent) {
            lastPercent = progress.progressInPercent;
            DisplayProgressBar(lastPercent, 100, 0xffff00ff);
        }
    }
    if (progress.currentFlashOp == FlashOp_Completed) {
        size = getBiosBuffer(data);
    }

    Flash_freeFlashFSM();
    return size;
}

static const char *getDumpName(const FlashBank bank) {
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
    default:
        return "bios";
    }
}

void dumpBank(void *bank) {
    const FlashBank      source = *(FlashBank *)bank;
    const unsigned char *data;
    unsigned int         size;

    busyLED();
    UiHeader("Dump BIOS");
    VIDEO_ATTR = 0xffc8c8c8;
    printk("\n           Reading flash...");
    size = readBank(source, &data);
    initialSetLED(LPCmodSettings.OSsettings.LEDColor);

    if (size != 0) {
        saveDump("bios", getDumpName(source), data, size);
    } else {
        UiHeader("Error!!!");
        printk("\n           Unable to read this bank.");
        UIFooter();
    }
}

void eraseBank(void *bank) {
#ifdef FLASH
    EraseUserBank(*(FlashBank *)bank);
#endif
}

void enableNetflash(void *flashType) {
#ifdef FLASH
    BootVideoClearScreen(&jpegBackdrop, 0, 0xffff);
    printk("\n\n            Starting network interface.");
    VIDEO_ATTR = 0xffc8c8c8;

    if (eth_start()) {
        cromwellSuccess();
        debugSPIPrint(DEBUG_GENERAL_UI, "Starting network service\n");
        startNetFlash(*(WebServerOps *)flashType);
        while (cromwellLoop()) {
            if (netflashPostProcess()) {
                debugSPIPrint(DEBUG_GENERAL_UI, "Killing network service\n");
                break;
            }
        }

    } else {
        printk("\n\n            Starting network interface failed.\n            Press B or Back to return (keyboard: Esc).");
        while (risefall_xpad_BUTTON(TRIGGER_XPAD_KEY_B) != 1 && risefall_xpad_STATE(XPAD_STATE_BACK) != 1) {
            cromwellLoop();
        }
    }
#endif
}

void FlashFooter(void) {
    UIFooter();
    initialSetLED(LPCmodSettings.OSsettings.LEDColor);
}
