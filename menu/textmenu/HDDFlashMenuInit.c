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

#define MAX_ENTRIES 4096

// Partition or disc, and folder currently shown. Only one can be browsed at a time.
static FATXPartition *browsedPartition;
static ISODisc       *browsedDisc;
static char           browsedPath[256];

static void           showMessage(const char *message) {
    UiHeader("Flash menu");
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

static bool isBiosSize(uint32_t size) {
    return size == 256 * 1024 || size == 512 * 1024 || size == 1024 * 1024;
}

// Also tells the user if it isn't.
static bool isDiscStillThere(void) {
    if (browsedDisc != NULL && ISOIsSameDisc(browsedDisc) == false) {
        showMessage("Disc changed or unreadable. Go back and select CD again.");
        return false;
    }
    return true;
}

static void openFile(void *entry) {
    if (isDiscStillThere() == false) {
        return;
    }

    if (browsedDisc != NULL) {
        FlashBiosFromCD(browsedDisc, entry);
    } else {
        FlashBiosFromHDD(browsedPartition, entry);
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
    } else {
        count = FATXReadDir(browsedPartition, folder->start, entries, MAX_ENTRIES);
    }
    if (count < 0) {
        free(entries);
        showMessage("Unable to read this folder.");
        return;
    }

    // Only keep folders and what can be a BIOS.
    for (int i = 0; i < count; i++) {
        if (entries[i].isDirectory || isBiosSize(entries[i].size)) {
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
        strcpy(items[0].szCaption, "No BIOS files or folders.");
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

static void addDrive(TEXTMENU *menu, const char *caption) {
    TEXTMENUITEM *itemPtr = calloc(1, sizeof(TEXTMENUITEM));

    strcpy(itemPtr->szCaption, caption);
    itemPtr->functionPtr     = openDrive;
    itemPtr->functionDataPtr = (void *)caption; // Starts with the drive letter
    TextMenuAddItem(menu, itemPtr);
}

// Only supports BIOS file fetch from Master HDD.
void HDDFlashMenuDynamic(void *unused) {
    TEXTMENU      *menuPtr = calloc(1, sizeof(TEXTMENU));
    FATXPartition *partition;

    strcpy(menuPtr->szCaption, "HDD : select drive");

    addDrive(menuPtr, "C:");
    addDrive(menuPtr, "E:");

    // Not every HDD has these.
    partition = FATXOpenDrive(0, 'F');
    if (partition != NULL) {
        CloseFATXPartition(partition);
        addDrive(menuPtr, "F:");
    }
    partition = FATXOpenDrive(0, 'G');
    if (partition != NULL) {
        CloseFATXPartition(partition);
        addDrive(menuPtr, "G:");
    }

    ResetDrawChildTextMenu(menuPtr);
}

void CDFlashMenuDynamic(void *cdromId) {
    browsedDisc = malloc(sizeof(ISODisc));
    if (browsedDisc == NULL) {
        showMessage("Not enough memory.");
        return;
    }

    if (openFlashDisc(*(int *)cdromId, browsedDisc)) {
        strcpy(browsedPath, "CD:\\");
        browseFolder(&browsedDisc->root);
    }

    free(browsedDisc);
    browsedDisc = NULL;
}
