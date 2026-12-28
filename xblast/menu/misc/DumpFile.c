/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#include "DumpFile.h"
#include "BootFAT.h"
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

// These never replace an older dump, it can be the only copy of the original. filename receives the name that was used.

static bool writeToFATX(FATXPartition* partition, int folderCluster, const bool isDefault, char* filename) {
    FATXFILEINFO fileinfo;

    if (isDefault) {
        folderCluster = FATXMakeDir(partition, folderCluster, DUMP_FOLDER);
        if (folderCluster != -1) {
            folderCluster = FATXMakeDir(partition, folderCluster, dump.folder);
        }
        if (folderCluster == -1) {
            return false;
        }
    }

    for (int i = 1; i <= DUMP_MAX_NUMBER; i++) {
        setFilename(filename, i);
        if (FATXFindFile(partition, filename, folderCluster, &fileinfo) == false) {
            return FATXWriteFile(partition, folderCluster, filename, dump.data, dump.size);
        }
    }
    return false;
}

static bool writeToFAT(FATVolume* volume, const DirEntry* selected, const bool isDefault, char* filename) {
    DirEntry parent, folder = *selected, file;

    if (isDefault && (FATMakeDir(volume, selected, DUMP_FOLDER, &parent) == false || FATMakeDir(volume, &parent, dump.folder, &folder) == false)) {
        return false;
    }

    for (int i = 1; i <= DUMP_MAX_NUMBER; i++) {
        int found;

        setFilename(filename, i);
        found = FATFind(volume, &folder, filename, &file);
        if (found != 1) {
            return found == 0 && FATWriteFile(volume, &folder, filename, dump.data, dump.size);
        }
    }
    return false;
}

static bool saveToFolder(const BrowsedFolder* selected, const bool isDefault) {
    char       filename[FATX_FILENAME_MAX + 1], defaultFolder[40] = "";
    const bool isRoot = selected->path[strlen(selected->path) - 1] == '\\';
    bool       isWritten;

    if (selected->partition != NULL) {
        isWritten = writeToFATX(selected->partition, selected->folder->start, isDefault, filename);
    } else {
        isWritten = writeToFAT(selected->volume, selected->folder, isDefault, filename);
    }

    if (isDefault) {
        sprintf(defaultFolder, DUMP_FOLDER "\\%s", dump.folder);
    }
    if (isWritten) {
        UiHeader("Success.");
        printk("\n           Saved to \"%s%s%s%s\" (%u bytes).", selected->path, defaultFolder, isRoot && isDefault == false ? "" : "\\", filename, dump.size);
    } else {
        UiHeader("Error!!!");
        printk("\n           Unable to write to \"%s%s\".\n           Is drive full or write protected?", selected->path, defaultFolder);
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
