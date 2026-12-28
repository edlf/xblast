/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#include "FileBrowser.h"
#include "BootFAT.h"
#include "BootFATX.h"
#include "BootIde.h"
#include "BootInterrupts.h"
#include "BootVideo.h"
#include "LEDMenuActions.h"
#include "MenuActions.h"
#include "USBDrives.h"
#include "drivers/usb/sys/xpad.h"
#include "i2c.h"
#include "iso_fs.h"
#include "lib/cromwell/cromString.h"
#include "lib/cromwell/cromSystem.h"
#include "lib/time/timeManagement.h"
#include "sortHelpers.h"
#include "statusMessages.h"
#include "string.h"
#include "video.h"
#include "xblast/modchip/BootLPCMod.h"
#include <stdlib.h>

#define MAX_ENTRIES        4096
#define MAX_FOLDER_ACTIONS 2 // Entries above the folders when selecting one

// Partition, volume or disc, and folder currently shown. Only one can be browsed at a time.
static const FileBrowserType   *browsedType; // NULL when selecting a folder
static const FolderBrowserType *browsedFolderType;
static bool                     isFolderUsed; // Close every menu of the browser
static FATXPartition           *browsedPartition;
static FATVolume               *browsedVolume;
static ISODisc                 *browsedDisc;
static char                     browsedPath[256];

static char                    *getTitle(void) {
    return browsedType != NULL ? browsedType->title : browsedFolderType->title;
}

static void showMessage(const char *message) {
    UiHeader(getTitle());
    printk("\n           %s\n", message);
    UIFooter();
}

// Each menu only closes itself. Called when going back to the one before it.
static void closeIfUsed(void) {
    if (isFolderUsed) {
        breakOutOfMenu = 1;
    }
}

// Folders first, then by name.
static bool isAfter(const DirEntry *a, const DirEntry *b) {
    if (a->isDirectory != b->isDirectory) {
        return b->isDirectory;
    }
    return strcmpbynum(a->name, b->name) > 0;
}

static void sortEntries(DirEntry *entries, int count) {
    for (int gap = count / 2; gap > 0; gap /= 2) {
        for (int i = gap; i < count; i++) {
            const DirEntry entry = entries[i];
            int            j     = i;
            for (; j >= gap && isAfter(&entries[j - gap], &entry); j -= gap) {
                entries[j] = entries[j - gap];
            }
            entries[j] = entry;
        }
    }
}

// Also tells the user if it isn't.
static bool isDiscStillThere(void) {
    if (browsedDisc != NULL && ISOIsSameDisc(browsedDisc) == false) {
        showMessage("Disc changed or unreadable. Go back and select CD again.");
        return false;
    }
    return true;
}

static void openFile(void *data) {
    const DirEntry *file = data;
    uint8_t        *buffer;
    bool            loaded;

    if (isDiscStillThere() == false) {
        return;
    }

    buffer = malloc(file->size);
    if (buffer == NULL) {
        showMessage("Not enough memory.");
        return;
    }

    if (browsedDisc != NULL) {
        loaded = ISOReadFile(browsedDisc, file, buffer);
    } else if (browsedVolume != NULL) {
        loaded = FATReadFile(browsedVolume, file, buffer);
    } else {
        FATXFILEINFO fileinfo;
        memset(&fileinfo, 0, sizeof(fileinfo));
        fileinfo.clusterId = file->start;
        fileinfo.fileSize  = file->size;
        fileinfo.buffer    = buffer;
        loaded             = FATXLoadFromDisk(browsedPartition, &fileinfo);
    }

    if (loaded) {
        browsedType->useFile(buffer, file->size);
    } else {
        free(buffer);
        showMessage("Unable to read this file.");
    }
}

static void openFolder(void *entry);

static void useFolder(const DirEntry *folder, const bool isDefault) {
    const BrowsedFolder selected = {.partition = browsedPartition, .volume = browsedVolume, .folder = folder, .path = browsedPath};

    isFolderUsed                 = browsedFolderType->useFolder(&selected, isDefault);
    closeIfUsed();
}

static void useThisFolder(void *folder) {
    useFolder(folder, false);
}

static void useDefaultFolder(void *root) {
    useFolder(root, true);
}

static void browseFolder(const DirEntry *folder) {
    TEXTMENU      menu;
    TEXTMENUITEM *items;
    DirEntry     *entries, *shown;
    int           count, kept = 0, first = 0;
    char          name[DIRENTRY_NAME_MAX + 3];

    if (isDiscStillThere() == false) {
        return;
    }

    entries = malloc(MAX_ENTRIES * sizeof(DirEntry));
    if (entries == NULL) {
        showMessage("Not enough memory.");
        return;
    }

    if (browsedDisc != NULL) {
        count = ISOReadDir(browsedDisc, folder, entries, MAX_ENTRIES);
    } else if (browsedVolume != NULL) {
        count = FATReadDir(browsedVolume, folder, entries, MAX_ENTRIES);
    } else {
        count = FATXReadDir(browsedPartition, folder->start, entries, MAX_ENTRIES);
    }
    if (count < 0) {
        free(entries);
        showMessage("Unable to read this folder.");
        return;
    }

    // Only keep folders and what can be used.
    for (int i = 0; i < count; i++) {
        if (entries[i].isDirectory || (browsedType != NULL && browsedType->isMatchingSize(entries[i].size))) {
            entries[kept++] = entries[i];
        }
    }
    sortEntries(entries, kept);

    // A single block for the whole menu. Every malloc takes at least 16KB, big folders would use all the memory.
    items = calloc(1, (MAX_FOLDER_ACTIONS + kept + 1) * sizeof(TEXTMENUITEM) + kept * sizeof(DirEntry));
    if (items == NULL) {
        free(entries);
        showMessage("Not enough memory.");
        return;
    }
    shown = (DirEntry *)&items[MAX_FOLDER_ACTIONS + kept + 1];
    memcpy(shown, entries, kept * sizeof(DirEntry));
    free(entries);

    memset(&menu, 0, sizeof(menu));
    menu.firstMenuItem = items;
    setFittingCaption(menu.szCaption, browsedPath, 100);

    if (browsedType == NULL) {
        if (browsedPath[strlen(browsedPath) - 1] == '\\') {
            strncpy(items[first].szCaption, browsedFolderType->defaultText, MENUCAPTIONSIZE);
            items[first].functionPtr = useDefaultFolder;
            first++;
        }
        strcpy(items[first].szCaption, "Save here");
        items[first].functionPtr = useThisFolder;
        first++;
        for (int i = 0; i < first; i++) {
            items[i].functionDataPtr = (void *)folder;
        }
    }

    for (int i = 0; i < kept; i++) {
        TEXTMENUITEM *item = &items[first + i];

        sprintf(name, shown[i].isDirectory ? "[%s]" : "%s", shown[i].name);
        setFittingCaption(item->szCaption, name, 120);
        item->functionPtr     = shown[i].isDirectory ? openFolder : openFile;
        item->functionDataPtr = &shown[i];
    }
    for (int i = 1; i < first + kept; i++) {
        items[i].previousMenuItem = &items[i - 1];
        items[i - 1].nextMenuItem = &items[i];
    }
    if (first + kept == 0) {
        strcpy(items[0].szCaption, browsedType->emptyText);
    }

    TextMenu(&menu, menu.firstMenuItem);
    free(items);
}

static void openFolder(void *data) {
    const DirEntry *folder = data;
    const uint32_t  length = strlen(browsedPath);

    if (length + 1 + strlen(folder->name) >= sizeof(browsedPath)) {
        showMessage("Too many nested folders.");
        return;
    }

    sprintf(&browsedPath[length], (browsedPath[length - 1] == '\\') ? "%s" : "\\%s", folder->name);
    browseFolder(folder);
    browsedPath[length] = '\0'; // Back to the parent folder
    closeIfUsed();
}

static void openDrive(void *letter) {
    const char     drive = *(const char *)letter;
    const DirEntry root  = {.isDirectory = true, .start = FATX_ROOT_FAT_CLUSTER};

    browsedPartition     = FATXOpenDrive(0, drive);
    if (browsedPartition == NULL) {
        showMessage("No readable FATX partition on this drive.");
        return;
    }

    sprintf(browsedPath, "%c:\\", drive);
    browseFolder(&root);
    closeIfUsed();

    CloseFATXPartition(browsedPartition);
    browsedPartition = NULL;
}

static void browseFATDrive(const uint32_t drive, const USB_STORAGE_INFO *info) {
    browsedVolume = malloc(sizeof(FATVolume));
    if (browsedVolume == NULL) {
        showMessage("Not enough memory.");
        return;
    }

    if (FATOpenUSBDrive(drive, info, browsedVolume)) {
        browseFolder(&browsedVolume->root);
        closeIfUsed();
    } else {
        showMessage("No readable FAT, exFAT or FATX file system on this drive.");
    }

    free(browsedVolume);
    browsedVolume = NULL;
}

static void browseUSBDrive(void *data) {
    const uint32_t   drive = *(const int *)data;
    const DirEntry   root  = {.isDirectory = true, .start = FATX_ROOT_FAT_CLUSTER};
    USB_STORAGE_INFO info;

    if (openUSBDrive(drive, getTitle(), &info) == false) {
        return;
    }

    sprintf(browsedPath, "usb%u:\\", drive);

    // Memory units always use FATX, other drives can too.
    browsedPartition = FATXOpenUSBDrive(drive, &info);
    if (browsedPartition == NULL) {
        browseFATDrive(drive, &info);
        return;
    }

    browseFolder(&root);
    closeIfUsed();

    CloseFATXPartition(browsedPartition);
    browsedPartition = NULL;
}

static void addDrive(TEXTMENU *menu, const char *caption) {
    addMenuItem(menu, caption, openDrive, (void *)caption); // Starts with the drive letter
}

static void addHDDDrives(TEXTMENU *menu) {
    FATXPartition *partition;

    addDrive(menu, "C:");
    addDrive(menu, "E:");

    // Not every HDD has these.
    partition = FATXOpenDrive(0, 'F');
    if (partition != NULL) {
        CloseFATXPartition(partition);
        addDrive(menu, "F:");
    }
    partition = FATXOpenDrive(0, 'G');
    if (partition != NULL) {
        CloseFATXPartition(partition);
        addDrive(menu, "G:");
    }
}

static void browseDrives(const char *title) {
    TEXTMENU *menuPtr = newTextMenu(title);

    if (tsaHarddiskInfo[0].m_fDriveExists && tsaHarddiskInfo[0].m_fAtapi == 0) {
        addHDDDrives(menuPtr);
    }

    addUSBDrives(menuPtr, browseUSBDrive);

    if (menuPtr->firstMenuItem == NULL) {
        addMenuItem(menuPtr, "No drive connected", NULL, NULL);
    }

    ResetDrawChildTextMenu(menuPtr);
    isFolderUsed = false; // All closed
}

void browseDriveFiles(const FileBrowserType *type) {
    browsedType = type;
    browseDrives("Select drive");
}

void browseDriveFolders(const FolderBrowserType *type) {
    browsedType       = NULL;
    browsedFolderType = type;
    browseDrives(type->title);
}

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
static bool openDisc(const int cdromId, ISODisc *disc) {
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
            UIFooter();
            initialSetLED(LPCmodSettings.OSsettings.LEDColor);
            return false;
        }
    }

    initialSetLED(LPCmodSettings.OSsettings.LEDColor);
    return true;
}

void browseCDFiles(const FileBrowserType *type, const int cdromId) {
    browsedType = type;
    browsedDisc = malloc(sizeof(ISODisc));
    if (browsedDisc == NULL) {
        showMessage("Not enough memory.");
        return;
    }

    if (openDisc(cdromId, browsedDisc)) {
        strcpy(browsedPath, "CD:\\");
        browseFolder(&browsedDisc->root);
    }

    free(browsedDisc);
    browsedDisc = NULL;
}
