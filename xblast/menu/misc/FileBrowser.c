// SPDX-License-Identifier: GPL-2.0-or-later

#include "FileBrowser.h"
#include "BootFATX.h"
#include "BootIde.h"
#include "BootInterrupts.h"
#include "BootVideo.h"
#include "Drive.h"
#include "FileOperations.h"
#include "LEDMenuActions.h"
#include "MenuActions.h"
#include "ScrollBar.h"
#include "USBDrives.h"
#include "drivers/usb/sys/xpad.h"
#include "i2c.h"
#include "iso_fs.h"
#include "lib/misc/backgroundTasks.h"
#include "lib/misc/print.h"
#include "lib/time/timeManagement.h"
#include "statusMessages.h"
#include "string.h"
#include "video.h"
#include "xblast/modchip/ModchipControl.h"
#include <stdlib.h>

#define MAX_FOLDER_ACTIONS 2 // Entries above the folders when selecting one

// Drive or disc, and folder currently shown. Only one can be browsed at a time.
static const FileBrowserType*   browsedType; // NULL when selecting a folder
static const FolderBrowserType* browsedFolderType;
static bool                     isFolderUsed; // Close every menu of the browser
static Drive                    browsedDrive;
static ISODisc*                 browsedDisc; // NULL if it's a drive
static char                     browsedPath[256];

static char*                    getTitle(void) {
    return browsedType != NULL ? browsedType->title : browsedFolderType->title;
}

static void showMessage(const char* message) {
    UiHeader(getTitle());
    printk("\n%s\n", message);
    UIFooter();
}

// Each menu only closes itself. Called when going back to the one before it.
static void closeIfUsed(void) {
    if (isFolderUsed) {
        breakOutOfMenu = 1;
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

static bool readFile(const DirEntry* file, uint8_t* buffer) {
    FilePosition position = {0};

    if (browsedDisc != NULL) {
        return ISOReadFile(browsedDisc, file, buffer);
    }
    return driveReadNext(&browsedDrive, file, &position, buffer, file->size);
}

static void openFile(void* data) {
    const DirEntry* file = data;
    uint8_t*        buffer;

    if (isDiscStillThere() == false) {
        return;
    }

    buffer = malloc(file->size);
    if (buffer == NULL) {
        showMessage("Not enough memory.");
        return;
    }

    if (readFile(file, buffer)) {
        browsedType->useFile(buffer, file->size, file->name);
    } else {
        free(buffer);
        showMessage("Unable to read this file.");
    }
}

static void openFolder(void* entry);

static void useFolder(const DirEntry* folder, const bool isDefault) {
    const BrowsedFolder selected = {.drive = &browsedDrive, .folder = folder, .path = browsedPath};

    isFolderUsed                 = browsedFolderType->useFolder(&selected, isDefault);
    closeIfUsed();
}

static void useThisFolder(void* folder) {
    useFolder(folder, false);
}

static void useDefaultFolder(void* root) {
    useFolder(root, true);
}

// The folders in it, and the files that can be used. The result has to be freed, it's NULL if it failed.
static DirEntry* listFolder(const DirEntry* folder, int* count) {
    DirEntry* entries = malloc(FOLDER_MAX_ENTRIES * sizeof(DirEntry));
    int       found;

    if (entries == NULL) {
        showMessage("Not enough memory.");
        return NULL;
    }

    if (browsedDisc != NULL) {
        found = ISOReadDir(browsedDisc, folder, entries, FOLDER_MAX_ENTRIES);
    } else {
        found = driveReadFolder(&browsedDrive, folder, entries, FOLDER_MAX_ENTRIES);
    }
    if (found < 0) {
        free(entries);
        showMessage("Unable to read this folder.");
        return NULL;
    }

    *count = 0;
    for (int i = 0; i < found; i++) {
        if (entries[i].isDirectory || (browsedType != NULL && browsedType->isMatchingSize(entries[i].size))) {
            entries[*count] = entries[i];
            (*count)++;
        }
    }
    sortEntries(entries, *count);
    return entries;
}

static void setFolderAction(TEXTMENUITEM* item, const char* text, void (*action)(void* folder), const DirEntry* folder) {
    strncpy(item->caption, text, MENUCAPTIONSIZE);
    item->action     = action;
    item->actionData = (void*)folder;
}

// When selecting a folder. Returns how many there are.
static int addFolderActions(TEXTMENUITEM* items, const DirEntry* folder) {
    const bool isRoot = browsedPath[strlen(browsedPath) - 1] == '\\';
    int        count  = 0;

    if (isRoot) {
        setFolderAction(&items[count], browsedFolderType->defaultText, useDefaultFolder, folder);
        count++;
    }
    setFolderAction(&items[count], "Save here", useThisFolder, folder);
    count++;
    return count;
}

static void setEntryItem(TEXTMENUITEM* item, DirEntry* entry) {
    char name[DIRENTRY_NAME_MAX + 3];

    sprintf(name, entry->isDirectory ? "[%s]" : "%s", entry->name);
    setFittingCaption(item->caption, name, MENU_INDENT);
    item->action     = entry->isDirectory ? openFolder : openFile;
    item->actionData = entry;
}

// The entries are copied. The result has to be freed, it's NULL if it failed.
static TEXTMENUITEM* makeMenuItems(const DirEntry* folder, const DirEntry* entries, int entryCount) {
    const int     maxItems = MAX_FOLDER_ACTIONS + entryCount + 1;
    TEXTMENUITEM* items;
    DirEntry*     shown;
    int           count = 0;

    // A single block for the whole menu. Every malloc takes at least 16KB, big folders would use all the memory.
    items               = calloc(1, maxItems * sizeof(TEXTMENUITEM) + entryCount * sizeof(DirEntry));
    if (items == NULL) {
        showMessage("Not enough memory.");
        return NULL;
    }
    shown = (DirEntry*)&items[maxItems]; // After the items
    memcpy(shown, entries, entryCount * sizeof(DirEntry));

    if (browsedType == NULL) {
        count = addFolderActions(items, folder);
    } else if (entryCount == 0) {
        strcpy(items[0].caption, browsedType->emptyText);
    }
    for (int i = 0; i < entryCount; i++) {
        setEntryItem(&items[count], &shown[i]);
        count++;
    }
    for (int i = 1; i < count; i++) {
        items[i].previousMenuItem = &items[i - 1];
        items[i - 1].nextMenuItem = &items[i];
    }
    return items;
}

static void browseFolder(const DirEntry* folder) {
    TEXTMENU      menu;
    TEXTMENUITEM* items;
    DirEntry*     entries;
    int           count;

    if (isDiscStillThere() == false) {
        return;
    }

    entries = listFolder(folder, &count);
    if (entries == NULL) {
        return;
    }
    items = makeMenuItems(folder, entries, count);
    free(entries);
    if (items == NULL) {
        return;
    }

    memset(&menu, 0, sizeof(menu));
    menu.firstMenuItem = items;
    menu.visibleCount  = getFittingItemCount();
    menu.hasBorder     = true;
    setFittingCaption(menu.caption, browsedPath, TITLE_INDENT);

    TextMenu(&menu, menu.firstMenuItem);
    free(items);
}

static void openFolder(void* data) {
    const DirEntry* folder = data;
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

// Also closes it
static void browseOpenDrive(void) {
    sprintf(browsedPath, "%s\\", browsedDrive.root.name);
    browseFolder(&browsedDrive.root);
    closeIfUsed();
    driveClose(&browsedDrive);
}

static void browseHDDDrive(void* data) {
    const char* name = data; // Starts with the drive letter

    driveSetPartition(&browsedDrive, FATXOpenDrive(0, name[0]), name);
    if (driveIsOpen(&browsedDrive) == false) {
        showMessage("No readable FATX partition on this drive.");
        return;
    }
    browseOpenDrive();
}

static void browseUSBDrive(void* data) {
    const uint32_t   number = *(const int*)data;
    USB_STORAGE_INFO info;
    char             name[8];

    if (openUSBDrive(number, getTitle(), &info) == false) {
        return;
    }

    sprintf(name, "usb%u:", number);
    if (driveOpenUSB(&browsedDrive, number, &info, name) == false) {
        showMessage("No readable FAT, exFAT or FATX file system on this drive.");
        return;
    }
    if (browsedDrive.volume != NULL) {
        browsedDrive.volume->showHidden = false;
    }
    browseOpenDrive();
}

static void addHDDDrive(TEXTMENU* menu, const char* name) {
    addMenuItem(menu, name, browseHDDDrive, (void*)name);
}

// Not every HDD has these
static void addExtendedDrive(TEXTMENU* menu, const char* name) {
    FATXPartition* partition = FATXOpenDrive(0, name[0]);

    if (partition != NULL) {
        CloseFATXPartition(partition);
        addHDDDrive(menu, name);
    }
}

static void browseDrives(const char* title) {
    TEXTMENU* menuPtr = newTextMenu(title);

    if (isHardDrive(0)) {
        addHDDDrive(menuPtr, "C:");
        addHDDDrive(menuPtr, "E:");
        addExtendedDrive(menuPtr, "F:");
        addExtendedDrive(menuPtr, "G:");
    }
    addUSBDrives(menuPtr, browseUSBDrive);

    if (menuPtr->firstMenuItem == NULL) {
        addMenuItem(menuPtr, "No drive connected", NULL, NULL);
    }

    ResetDrawChildTextMenu(menuPtr);
    isFolderUsed = false; // All closed
}

void browseDriveFiles(const FileBrowserType* type) {
    browsedType = type;
    browseDrives("Select drive");
}

void browseDriveFolders(const FolderBrowserType* type) {
    browsedType       = NULL;
    browsedFolderType = type;
    browseDrives(type->title);
}

static bool waitForDisc(const int cdromId, ISODisc* disc, int attempts) {
    while (attempts-- > 0) {
        if (ISOOpenDisc(cdromId, disc)) {
            return true;
        }
        wait_ms(250);
    }
    return false;
}

static bool checkDisc(const int cdromId, ISODisc* disc, int attempts) {
    textColor = getTheme()->dimText;
    printk("\nChecking disc");
    dots();
    return waitForDisc(cdromId, disc, attempts);
}

// Returns false if the user cancels
static bool askForDisc(void) {
    // Needs to be changed for non-xbox drives, which don't have an eject line
    // Need to send ATA eject command.
    smcWrite(SMC_REG_TRAY, SMC_TRAY_EJECT);
    printWarningMark();
    textColor = getTheme()->text;
    printk("\nPlease insert a data disc, then press 'A' (keyboard: Enter).\nPress 'B' to cancel (keyboard: Esc).\n");
    inputLED();

    wait_ms(1000); // Wait for DVD to become responsive to inject command

    while (true) {
        runBackgroundTasks();
        if (isAPressed()) {
            smcWrite(SMC_REG_TRAY, SMC_TRAY_CLOSE);
            break; // Without waiting for the tray, other drives than the Xbox ones can't report that it's closing
        }
        if (isCancelPressed()) {
            smcWrite(SMC_REG_TRAY, SMC_TRAY_CLOSE);
            return false;
        }
        if (trayState == TRAY_CLOSING) { // Pushed by the user, or with the eject button
            break;
        }
        wait_ms(10);
    }
    wait_ms(500);
    return true;
}

// Asks for a disc if there isn't one that can be read in the drive.
static bool openDisc(const int cdromId, ISODisc* disc) {
    bool found;

    busyLED();
    UiHeader("CD");

    smcWrite(SMC_REG_TRAY, SMC_TRAY_CLOSE);
    found = checkDisc(cdromId, disc, 16); // 4 seconds, it takes a while to spin up
    if (found == false && askForDisc()) {
        busyLED();
        found = checkDisc(cdromId, disc, 48);
        if (found == false) {
            printErrorMark();
            printk("\n\nNo readable data disc found.\n");
            UIFooter();
        }
    }

    initialSetLED(xblastSettings.OSsettings.LEDColor);
    return found;
}

void browseCDFiles(const FileBrowserType* type, const int cdromId) {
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
