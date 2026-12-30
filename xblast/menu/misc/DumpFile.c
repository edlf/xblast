// SPDX-License-Identifier: GPL-2.0-or-later

#include "DumpFile.h"
#include "BootFATX.h"
#include "FileBrowser.h"
#include "MenuActions.h"
#include "lib/cromwell/cromString.h"
#include "string.h"

#define DUMP_FOLDER     "XBlast"
#define DUMP_MAX_NUMBER 999

// What's being saved. The menu functions don't have room for it.
static struct {
    char*          folder;
    const char*    name;
    const uint8_t* data;
    uint32_t       size;
} dump;

static void setFilename(char* filename, const int number) {
    sprintf(filename, "%s_%d.bin", dump.name, number);
}

// Never replaces an older dump, it can be the only copy of the original. filename receives the name that was used.
static bool writeDump(const Drive* drive, const DirEntry* folder, char* filename) {
    DirEntry existing;

    for (int i = 1; i <= DUMP_MAX_NUMBER; i++) {
        int found;

        setFilename(filename, i);
        found = driveFind(drive, folder, filename, &existing);
        if (found == 0) {
            return driveWriteFile(drive, folder, filename, dump.data, dump.size);
        }
        if (found < 0) { // Unreadable
            return false;
        }
    }
    return false;
}

static bool writeToDefaultFolder(const Drive* drive, const DirEntry* root, char* filename) {
    DirEntry parent, folder;

    return driveMakeFolder(drive, root, DUMP_FOLDER, &parent) && driveMakeFolder(drive, &parent, dump.folder, &folder) &&
           writeDump(drive, &folder, filename);
}

static bool saveToFolder(const BrowsedFolder* selected, const bool isDefault) {
    char       filename[FATX_FILENAME_MAX + 1], defaultFolder[40] = "";
    const bool isRoot = selected->path[strlen(selected->path) - 1] == '\\';
    bool       isWritten;

    if (isDefault) {
        isWritten = writeToDefaultFolder(selected->drive, selected->folder, filename);
        sprintf(defaultFolder, DUMP_FOLDER "\\%s", dump.folder);
    } else {
        isWritten = writeDump(selected->drive, selected->folder, filename);
    }

    if (isWritten) {
        UiHeader("Success.");
        printk("\nSaved to \"%s%s%s%s\" (%u bytes).", selected->path, defaultFolder, isRoot && isDefault == false ? "" : "\\", filename, dump.size);
    } else {
        UiHeader("Error");
        printk("\nUnable to write to \"%s%s\".\nIs drive full or write protected?", selected->path, defaultFolder);
    }
    UIFooter();
    return isWritten; // Or select another folder
}

void saveDump(char* folder, const char* name, const uint8_t* data, const uint32_t size) {
    char                    defaultText[MENUCAPTIONSIZE + 1];
    const FolderBrowserType browser = {
        .title       = "Save to",
        .defaultText = defaultText,
        .useFolder   = saveToFolder,
    };

    sprintf(defaultText, "Save in \\" DUMP_FOLDER "\\%s", folder);
    dump.folder = folder;
    dump.name   = name;
    dump.data   = data;
    dump.size   = size;
    browseDriveFolders(&browser);
}
