/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#include "DumpFile.h"
#include "BootFATX.h"
#include "MenuActions.h"
#include "boot.h"
#include "cromwell.h"
#include "string.h"

// Never replaces an older dump, it can be the only copy of the original. filename receives the name that was used.
static bool writeDump(FATXPartition *partition, char *folder, const char *name, char *filename, const unsigned char *data, const unsigned int size) {
    FATXFILEINFO fileinfo;
    int          folderCluster = FATXMakeDir(partition, FATX_ROOT_FAT_CLUSTER, "XBlast");

    if (folderCluster != -1) {
        folderCluster = FATXMakeDir(partition, folderCluster, folder);
    }
    if (folderCluster == -1) {
        return false;
    }

    for (int i = 1; i < 1000; i++) {
        sprintf(filename, "%s_%d.bin", name, i);
        if (FATXFindFile(partition, filename, folderCluster, &fileinfo) == false) {
            return FATXWriteFile(partition, folderCluster, filename, data, size);
        }
    }
    return false;
}

void saveDumpToHDD(char *folder, const char *name, const unsigned char *data, const unsigned int size) {
    FATXPartition *partition = FATXOpenDrive(0, 'E');
    char           filename[FATX_FILENAME_MAX + 1];
    bool           written;

    if (partition == NULL) {
        UiHeader("Error!!!");
        printk("\n           Unable to open E:. Is drive formatted?");
    } else {
        written = writeDump(partition, folder, name, filename, data, size);
        CloseFATXPartition(partition);

        if (written) {
            UiHeader("Success.");
            printk("\n           Saved to \"E:\\XBlast\\%s\\%s\" (%u bytes).", folder, filename, size);
        } else {
            UiHeader("Error!!!");
            printk("\n           Unable to write to \"E:\\XBlast\\%s\". Is drive full?", folder);
        }
    }
    UIFooter();
}
