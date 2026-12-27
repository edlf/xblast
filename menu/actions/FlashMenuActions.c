/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/
#include "FlashMenuActions.h"
#include "BootFATX.h"
#include "BootIde.h"
#include "FlashDriver.h"
#include "FlashUi.h"
#include "Gentoox.h"
#include "LEDMenuActions.h"
#include "MenuActions.h"
#include "TextMenu.h"
#include "WebServerOps.h"
#include "boot.h"
#include "i2c.h"
#include "lib/LPCMod/BootLPCMod.h"
#include "lib/cromwell/cromString.h"
#include "lib/cromwell/cromSystem.h"
#include "lib/time/timeManagement.h"
#include "lpcmod_v1.h"
#include "memory_layout.h"
#include "string.h"
#include "video.h"

extern int  etherboot(void);

static bool waitForDisc(const int cdromId, ISODisc *disc, int attempts) {
    while (attempts-- > 0) {
        if (ISOOpenDisc(cdromId, disc)) {
            return true;
        }
        wait_ms(250);
    }
    return false;
}

// Ask for a disc if there isn't one that can be read in the drive.
bool openFlashDisc(const int cdromId, ISODisc *disc) {
    bool found;

    busyLED();
    UiHeader("CD");

    // See if we already have a CDROM in the drive
    // Try for 4 seconds - takes a while to 'spin up'.
    I2CTransmitWord(0x10, 0x0c01); // close DVD tray
    VIDEO_ATTR = 0xffc8c8c8;
    printk("\n           Checking disc");
    dots();
    found = waitForDisc(cdromId, disc, 16);

    if (!found) {
        // Needs to be changed for non-xbox drives, which don't have an eject line
        // Need to send ATA eject command.
        I2CTransmitWord(0x10, 0x0c00); // eject DVD tray
        cromwellWarning();
        VIDEO_ATTR = 0xffeeeeff;
        printk("\n           Please insert a data disc, then press 'A' (keyboard: Enter).\n           Press 'B' to cancel (keyboard: Esc).\n");
        inputLED();

        wait_ms(1000); // Wait for DVD to become responsive to inject command

        while (cromwellLoop()) {
            // Make button 'A' close the DVD tray
            if (risefall_xpad_BUTTON(TRIGGER_XPAD_KEY_A) == 1) {
                I2CTransmitWord(0x10, 0x0c01);
                // May as well break here too incase the drive is
                // a non-standard Xbox drive and can't report whether the
                // tray is closing or not.
                wait_ms(500);
                break;
            }

            if (risefall_xpad_BUTTON(TRIGGER_XPAD_KEY_B) == 1 || risefall_xpad_STATE(XPAD_STATE_BACK) == 1) {
                I2CTransmitWord(0x10, 0x0c01);
                initialSetLED(LPCmodSettings.OSsettings.LEDColor);
                return false;
            }

            // If the drive is closing, exit the loop.  This accounts
            // for people pushing the drive shut or even pressing the eject
            // button.
            if (DVD_TRAY_STATE == DVD_CLOSING) {
                wait_ms(500);
                break;
            }
            wait_ms(10);
        }

        busyLED();
        VIDEO_ATTR = 0xffc8c8c8;
        printk("\n           Checking disc");
        dots();
        found = waitForDisc(cdromId, disc, 48);

        if (!found) {
            cromwellError();
            printk("\n\n           No readable data disc found.\n");
            FlashFooter();
            return false;
        }
    }

    initialSetLED(LPCmodSettings.OSsettings.LEDColor);
    return true;
}

// Takes care of freeing buffer.
static void flashLoadedFile(unsigned char *buffer, const uint32_t size, const bool loaded) {
#ifdef FLASH
    if (loaded) {
        FlashFileFromBuffer(buffer, size, 1); // 1 to display confirmDialog
    } else {
        printk("\n\n\n\n\n           Loading BIOS failed");
        dots();
        cromwellError();
        UIFooter();
    }
#endif
    free(buffer);
}

void FlashBiosFromHDD(FATXPartition *partition, const DirEntry *file) {
    FATXFILEINFO fileinfo;

    memset(&fileinfo, 0, sizeof(fileinfo));
    fileinfo.clusterId = file->start;
    fileinfo.fileSize  = file->size;
    fileinfo.buffer    = malloc(file->size);

    flashLoadedFile(fileinfo.buffer, file->size, fileinfo.buffer != NULL && FATXLoadFromDisk(partition, &fileinfo));
}

void FlashBiosFromCD(const ISODisc *disc, const DirEntry *file) {
    unsigned char *buffer = malloc(file->size);

    flashLoadedFile(buffer, file->size, buffer != NULL && ISOReadFile(disc, file, buffer));
}

void enableNetflash(void *flashType) {
#ifdef FLASH
    static bool nicInit = false;
    BootVideoClearScreen(&jpegBackdrop, 0, 0xffff);
    printk("\n\n            Starting network interface.");
    VIDEO_ATTR = 0xffc8c8c8;

    if (nicInit == true || etherboot() == 0) {
        nicInit = true;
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

void enableWebupdate(void *whatever) {
#ifdef FLASH
    BootVideoClearScreen(&jpegBackdrop, 0, 0xffff);
    printk("\n\n");
    VIDEO_ATTR = 0xffc8c8c8;

    // initialiseNetwork ();
    // webUpdate ();
#endif
}

void FlashFooter(void) {
    UIFooter();
    initialSetLED(LPCmodSettings.OSsettings.LEDColor);
}
