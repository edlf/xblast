/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#include "BootFATX.h"
#include "BootIde.h"
#include "FlashMenuActions.h"
#include "MenuActions.h"
#include "MenuInits.h"
#include "boot.h"
#include "cromwell.h"
#include "sortHelpers.h"
#include "string.h"
#include "video.h"

// Partition and folder currently shown. Only one can be browsed at a time.
static FATXPartition *browsedPartition;
static char           browsedPath[256];

static void           showMessage(const char *message) {
    UiHeader("HDD Flash");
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
static bool isAfter(const FATXDirEntry *a, const FATXDirEntry *b) {
    if (a->isDirectory != b->isDirectory) {
        return b->isDirectory;
    }
    return strcmpbynum(a->name, b->name) > 0;
}

static void sortEntries(FATXDirEntry *entries, int count) {
    for (int gap = count / 2; gap > 0; gap /= 2) {
        for (int i = gap; i < count; i++) {
            const FATXDirEntry entry = entries[i];
            int                j     = i;
            for (; j >= gap && isAfter(&entries[j - gap], &entry); j -= gap) {
                entries[j] = entries[j - gap];
            }
            entries[j] = entry;
        }
    }
}

static bool isBiosSize(uint32_t size) {
    return size == 256 * 1024 || size == 512 * 1024 || size == 1024 * 1024;
}

static void openFile(void *entry) {
    FlashBiosFromHDD(browsedPartition, entry);
}

static void openFolder(void *entry);

static void browseFolder(uint32_t clusterId) {
    TEXTMENU      menu;
    TEXTMENUITEM *items;
    FATXDirEntry *entries, *shown;
    int           count, kept = 0;
    char          name[FATX_FILENAME_MAX + 3];

    entries = malloc(FATX_MAX_FILES_FOLDER * sizeof(FATXDirEntry));
    if (entries == NULL) {
        showMessage("Not enough memory.");
        return;
    }

    count = FATXReadDir(browsedPartition, clusterId, entries, FATX_MAX_FILES_FOLDER);
    if (count < 0) {
        free(entries);
        showMessage("Unable to read this folder.");
        return;
    }

    // Only keep folders and what can be a BIOS.
    for (int i = 0; i < count; i++) {
        if (entries[i].isDirectory || isBiosSize(entries[i].fileSize)) {
            entries[kept++] = entries[i];
        }
    }
    sortEntries(entries, kept);

    // A single block for the whole menu. Every malloc takes at least 16KB, big folders would use all the memory.
    items = calloc(1, (kept + 1) * sizeof(TEXTMENUITEM) + kept * sizeof(FATXDirEntry));
    if (items == NULL) {
        free(entries);
        showMessage("Not enough memory.");
        return;
    }
    shown = (FATXDirEntry *)&items[kept + 1];
    memcpy(shown, entries, kept * sizeof(FATXDirEntry));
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
        strcpy(items[0].szCaption, "No BIOS files or folders.");
    }

    TextMenu(&menu, menu.firstMenuItem);
    free(items);
}

static void openFolder(void *data) {
    const FATXDirEntry *folder = data;
    const unsigned int  length = strlen(browsedPath);

    if (length + 1 + strlen(folder->name) >= sizeof(browsedPath)) {
        showMessage("Too many nested folders.");
        return;
    }

    sprintf(&browsedPath[length], (browsedPath[length - 1] == '\\') ? "%s" : "\\%s", folder->name);
    browseFolder(folder->clusterId);
    browsedPath[length] = '\0'; // Back to the parent folder
}

// path is the drive letter, optionally followed by the name of a folder in its root.
static void openDrive(void *path) {
    const char *drive     = path;
    int         clusterId = FATX_ROOT_FAT_CLUSTER;

    browsedPartition      = FATXOpenDrive(0, drive[0]);
    if (browsedPartition == NULL) {
        showMessage("No readable FATX partition on this drive.");
        return;
    }

    sprintf(browsedPath, "%c:\\%s", drive[0], &drive[1]);
    if (drive[1] != '\0') {
        clusterId = FATXFindDir(browsedPartition, FATX_ROOT_FAT_CLUSTER, (char *)&drive[1]);
    }
    browseFolder(clusterId);

    CloseFATXPartition(browsedPartition);
    browsedPartition = NULL;
}

static void addDrive(TEXTMENU *menu, const char *path, const char *caption) {
    TEXTMENUITEM *itemPtr = calloc(1, sizeof(TEXTMENUITEM));

    strcpy(itemPtr->szCaption, caption);
    itemPtr->functionPtr     = openDrive;
    itemPtr->functionDataPtr = (void *)path;
    TextMenuAddItem(menu, itemPtr);
}

// Only supports BIOS file fetch from Master HDD.
void HDDFlashMenuDynamic(void *unused) {
    TEXTMENU      *menuPtr = calloc(1, sizeof(TEXTMENU));
    FATXPartition *partition;

    strcpy(menuPtr->szCaption, "HDD Flash : select drive");

    // Shortcut to the usual place
    partition = FATXOpenDrive(0, 'C');
    if (partition != NULL) {
        if (FATXFindDir(partition, FATX_ROOT_FAT_CLUSTER, "BIOS") > FATX_ROOT_FAT_CLUSTER) {
            addDrive(menuPtr, "CBIOS", "C:\\BIOS");
        }
        CloseFATXPartition(partition);
    }

    addDrive(menuPtr, "C", "C:");
    addDrive(menuPtr, "E", "E:");

    // Not every HDD has these.
    partition = FATXOpenDrive(0, 'F');
    if (partition != NULL) {
        CloseFATXPartition(partition);
        addDrive(menuPtr, "F", "F:");
    }
    partition = FATXOpenDrive(0, 'G');
    if (partition != NULL) {
        CloseFATXPartition(partition);
        addDrive(menuPtr, "G", "G:");
    }

    ResetDrawChildTextMenu(menuPtr);
}
