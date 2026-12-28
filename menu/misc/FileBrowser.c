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
#include "Gentoox.h"
#include "LEDMenuActions.h"
#include "MenuActions.h"
#include "asm/errno.h"
#include "boot.h"
#include "cromwell.h"
#include "drivers/usb/sys/usbstorage.h"
#include "i2c.h"
#include "iso_fs.h"
#include "lib/LPCMod/BootLPCMod.h"
#include "lib/cromwell/cromSystem.h"
#include "lib/time/timeManagement.h"
#include "sortHelpers.h"
#include "string.h"
#include "video.h"

#define MAX_ENTRIES 4096

// Partition, volume or disc, and folder currently shown. Only one can be browsed at a time.
static const FileBrowserType *browsedType;
static FATXPartition         *browsedPartition;
static FATVolume             *browsedVolume;
static ISODisc               *browsedDisc;
static char                   browsedPath[256];

static void                   showMessage(const char *message) {
    UiHeader(browsedType->title);
    printk("\n           %s\n", message);
    UIFooter();
}

static bool fitsScreen(const char *caption, unsigned int maxWidth) {
    char wide[MENUCAPTIONSIZE + 2] = "\2"; // Menus are drawn with big characters

    if (strlen(caption) > MENUCAPTIONSIZE) {
        return false;
    }
    strcpy(&wide[1], caption);
    return BootVideoGetStringTotalWidth(wide) <= maxWidth;
}

// Fill a caption with something that fits on the screen. Names that are too long lose their middle part.
static void setCaption(char *caption, const char *text, unsigned int indent) {
    const unsigned int maxWidth = vmode.width - 2 * vmode.xmargin - indent;
    char               clean[sizeof(browsedPath)], shortened[sizeof(browsedPath) + 4];
    unsigned int       length;

    for (length = 0; text[length] != '\0' && length < sizeof(clean) - 1; length++) {
        clean[length] = (text[length] < ' ' || text[length] > '~') ? '?' : text[length];
    }
    clean[length] = '\0';
    strcpy(shortened, clean);

    for (unsigned int kept = length; kept > 2 && fitsScreen(shortened, maxWidth) == false; kept--) {
        const unsigned int tail = (kept - 1) / 2;
        const unsigned int head = kept - 1 - tail;
        memcpy(shortened, clean, head);
        memcpy(&shortened[head], "...", 3);
        strcpy(&shortened[head + 3], &clean[length - tail]);
    }
    strncpy(caption, shortened, MENUCAPTIONSIZE); // Already zeroed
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
    unsigned char  *buffer;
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

static void browseFolder(const DirEntry *folder) {
    TEXTMENU      menu;
    TEXTMENUITEM *items;
    DirEntry     *entries, *shown;
    int           count, kept = 0;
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
        if (entries[i].isDirectory || browsedType->isMatchingSize(entries[i].size)) {
            entries[kept++] = entries[i];
        }
    }
    sortEntries(entries, kept);

    // A single block for the whole menu. Every malloc takes at least 16KB, big folders would use all the memory.
    items = calloc(1, (kept + 1) * sizeof(TEXTMENUITEM) + kept * sizeof(DirEntry));
    if (items == NULL) {
        free(entries);
        showMessage("Not enough memory.");
        return;
    }
    shown = (DirEntry *)&items[kept + 1];
    memcpy(shown, entries, kept * sizeof(DirEntry));
    free(entries);

    memset(&menu, 0, sizeof(menu));
    menu.firstMenuItem = items;
    setCaption(menu.szCaption, browsedPath, 100);

    for (int i = 0; i < kept; i++) {
        sprintf(name, shown[i].isDirectory ? "[%s]" : "%s", shown[i].name);
        setCaption(items[i].szCaption, name, 120);
        items[i].functionPtr      = shown[i].isDirectory ? openFolder : openFile;
        items[i].functionDataPtr  = &shown[i];
        items[i].previousMenuItem = (i > 0) ? &items[i - 1] : NULL;
        items[i].nextMenuItem     = (i < kept - 1) ? &items[i + 1] : NULL;
    }
    if (kept == 0) {
        strcpy(items[0].szCaption, browsedType->emptyText);
    }

    TextMenu(&menu, menu.firstMenuItem);
    free(items);
}

static void openFolder(void *data) {
    const DirEntry    *folder = data;
    const unsigned int length = strlen(browsedPath);

    if (length + 1 + strlen(folder->name) >= sizeof(browsedPath)) {
        showMessage("Too many nested folders.");
        return;
    }

    sprintf(&browsedPath[length], (browsedPath[length - 1] == '\\') ? "%s" : "\\%s", folder->name);
    browseFolder(folder);
    browsedPath[length] = '\0'; // Back to the parent folder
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

    CloseFATXPartition(browsedPartition);
    browsedPartition = NULL;
}

static void browseFATDrive(const unsigned int drive, const USB_STORAGE_INFO *info) {
    browsedVolume = malloc(sizeof(FATVolume));
    if (browsedVolume == NULL) {
        showMessage("Not enough memory.");
        return;
    }

    if (FATOpenUSBDrive(drive, info, browsedVolume)) {
        browseFolder(&browsedVolume->root);
    } else {
        showMessage("No readable FAT32, FAT16, FAT12 or FATX file system.\n           exFAT and NTFS aren't supported.");
    }

    free(browsedVolume);
    browsedVolume = NULL;
}

static const char *getUSBErrorText(const int error) {
    switch (error) {
    case -ENODEV:
        return "This drive isn't connected anymore.";
    case -ENOMEDIUM:
        return "There is no card in this drive.";
    case -EOPNOTSUPP:
        return "This kind of drive isn't supported.";
    default:
        return "Unable to read this drive.";
    }
}

static void openUSBDrive(void *data) {
    const unsigned int drive = *(const int *)data;
    const DirEntry     root  = {.isDirectory = true, .start = FATX_ROOT_FAT_CLUSTER};
    USB_STORAGE_INFO   info;
    int                result;

    UiHeader(browsedType->title);
    printk("\n           Checking usb%u", drive); // Some take a while to get ready
    dots();

    result = UsbStorageOpen(drive, &info);
    if (result != 0) {
        showMessage(getUSBErrorText(result));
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

void browseDriveFiles(const FileBrowserType *type) {
    TEXTMENU *menuPtr = newTextMenu("Select drive");

    browsedType       = type;

    if (tsaHarddiskInfo[0].m_fDriveExists && tsaHarddiskInfo[0].m_fAtapi == 0) {
        addHDDDrives(menuPtr);
    }

    // Sticks and memory units. Not opened yet, that can take a while.
    for (int i = 0; i < USB_STORAGE_MAX_DRIVES; i++) {
        if (UsbStorageIsAttached(i)) {
            char caption[8];

            sprintf(caption, "usb%d:", i);
            addMenuItemWithValue(menuPtr, caption, openUSBDrive, i);
        }
    }

    if (menuPtr->firstMenuItem == NULL) {
        addMenuItem(menuPtr, "No drive connected", NULL, NULL);
    }

    ResetDrawChildTextMenu(menuPtr);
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
