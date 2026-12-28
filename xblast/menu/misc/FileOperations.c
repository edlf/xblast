/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/
// Copying and deleting files and folders, between any two drives

#include "FileOperations.h"
#include "sortHelpers.h"
#include "string.h"
#include <stdlib.h>

#define MAX_DEPTH 32 // Of folders in folders. A damaged drive can have one inside itself.

static struct {
    ProgressFunction showProgress;
    uint64_t         done, total; // In bytes
    const Drive     *drive;       // Where the files are
    uint32_t         target;      // Folder that can't be one of those that are copied, 0 if there's none
    char             error[DIRENTRY_NAME_MAX + 120];
} operation;

// The file being copied
typedef struct {
    const Drive    *drive;
    const DirEntry *file;
    FilePosition    position;
    bool            hasFailed, isCancelled;
} FileReader;

const char *getFileError(void) {
    return operation.error;
}

static bool fail(const char *error, const char *name) {
    sprintf(operation.error, "%s\n           \"%s\"", error, name);
    return false;
}

static bool showProgress(const char *name) {
    return operation.showProgress(name, operation.done, operation.total);
}

static bool isAfter(const DirEntry *a, const DirEntry *b) {
    if (a->isDirectory != b->isDirectory) {
        return b->isDirectory;
    }
    return strcmpbynum(a->name, b->name) > 0;
}

void sortEntries(DirEntry *entries, int count) {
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

int readFolder(const Drive *drive, const DirEntry *folder, DirEntry *entries, int count) {
    return drive->partition != NULL ? FATXReadDir(drive->partition, folder->start, entries, count) : FATReadDir(drive->volume, folder, entries, count);
}

static int findFile(const Drive *drive, const DirEntry *folder, const char *name, DirEntry *result) {
    return drive->partition != NULL ? FATXFind(drive->partition, folder->start, name, result) : FATFind(drive->volume, folder, name, result);
}

static bool makeFolder(const Drive *drive, const DirEntry *parent, const char *name, DirEntry *result) {
    if (drive->partition == NULL) {
        return FATMakeDir(drive->volume, parent, name, result);
    }
    return FATXMakeDir(drive->partition, parent->start, name) != -1 && FATXFind(drive->partition, parent->start, name, result) == 1;
}

// Everything in a folder, to be freed. Fails instead of leaving something out.
static DirEntry *readWholeFolder(const DirEntry *folder, int *count) {
    DirEntry *all = calloc(FOLDER_MAX_ENTRIES + 1, sizeof(DirEntry));
    DirEntry *entries;

    if (all == NULL) {
        fail("Not enough memory.", folder->name);
        return NULL;
    }
    *count = readFolder(operation.drive, folder, all, FOLDER_MAX_ENTRIES + 1);
    if (*count < 0 || *count > FOLDER_MAX_ENTRIES) {
        free(all);
        fail(*count < 0 ? "Unable to read this folder:" : "There are too many files in this folder:", folder->name);
        return NULL;
    }

    // There can be one for each level, only keep what's needed.
    entries = malloc((*count + 1) * sizeof(DirEntry));
    if (entries == NULL) {
        fail("Not enough memory.", folder->name);
    } else {
        memcpy(entries, all, *count * sizeof(DirEntry));
    }
    free(all);
    return entries;
}

// Before anything is changed: finds out the total size, and if every folder can be read.
static bool checkTree(const DirEntry *file, const int depth) {
    DirEntry *entries;
    int       count;
    bool      result = true;

    if (showProgress(file->name) == false) {
        return fail("Cancelled.", file->name);
    }
    if (file->isDirectory == false) {
        operation.total += file->size;
        return file->size != 0xffffffff || fail("Files of 4GB or more can't be used:", file->name);
    }
    if (depth == MAX_DEPTH || file->start == operation.drive->root.start) {
        return fail("Too many folders inside each other, or the drive is damaged:", file->name);
    }
    if (operation.target != 0 && file->start == operation.target) {
        return fail("A folder can't be copied into itself:", file->name);
    }

    entries = readWholeFolder(file, &count);
    if (entries == NULL) {
        return false;
    }
    for (int i = 0; i < count && result; i++) {
        result = checkTree(&entries[i], depth + 1);
    }
    free(entries);
    return result;
}

static bool startOperation(const Drive *drive, const DirEntry *files, const int count, const uint32_t target, ProgressFunction showProgress) {
    bool result            = true;

    operation.showProgress = showProgress;
    operation.drive        = drive;
    operation.target       = target;
    operation.done         = 0;
    operation.total        = 0;
    for (int i = 0; i < count && result; i++) {
        result = checkTree(&files[i], 0);
    }
    return result;
}

static bool readNext(void *context, uint8_t *buffer, uint32_t length) {
    FileReader *reader = context;

    if (showProgress(reader->file->name) == false) {
        reader->isCancelled = true;
        return false;
    }
    if (reader->drive->partition != NULL) {
        reader->hasFailed = FATXReadNext(reader->drive->partition, reader->file, &reader->position, buffer, length) == false;
    } else {
        reader->hasFailed = FATReadNext(reader->drive->volume, reader->file, &reader->position, buffer, length) == false;
    }
    operation.done += length;
    return reader->hasFailed == false;
}

static bool copyOneFile(const DirEntry *file, const Drive *to, const DirEntry *toFolder) {
    FileReader       reader = {.drive = operation.drive, .file = file};
    const FileSource source = {.read = readNext, .context = &reader};
    bool             result;

    if (to->partition != NULL) {
        result = FATXWriteFileFrom(to->partition, toFolder->start, file->name, &source, file->size);
    } else {
        result = FATWriteFileFrom(to->volume, toFolder, file->name, &source, file->size);
    }
    if (result) {
        return true;
    }
    if (reader.isCancelled) {
        return fail("Cancelled. This one wasn't copied:", file->name);
    }
    if (reader.hasFailed) {
        return fail("Unable to read this file:", file->name);
    }
    return fail("Unable to write this file. The drive may be full or write\n           protected, or it can't have a file of that name:", file->name);
}

static bool copyTree(const DirEntry *file, const Drive *to, const DirEntry *toFolder) {
    DirEntry  newFolder;
    DirEntry *entries;
    int       count;
    bool      result = true;

    if (file->isDirectory == false) {
        return copyOneFile(file, to, toFolder);
    }
    if (showProgress(file->name) == false) {
        return fail("Cancelled. This one wasn't copied:", file->name);
    }
    if (makeFolder(to, toFolder, file->name, &newFolder) == false) {
        return fail("Unable to create this folder. The drive may be full or write\n           protected, or it can't have a folder of that name:", file->name);
    }

    entries = readWholeFolder(file, &count);
    if (entries == NULL) {
        return false;
    }
    for (int i = 0; i < count && result; i++) {
        result = copyTree(&entries[i], to, &newFolder);
    }
    free(entries);
    return result;
}

static bool isNewName(const Drive *drive, const DirEntry *folder, const char *name) {
    DirEntry  existing;
    const int found = findFile(drive, folder, name, &existing);

    if (found != 0) {
        return fail(found == 1 ? "There's already something of that name:" : "Unable to read the folder to put this in:", name);
    }
    return true;
}

bool createFolder(const Drive *drive, const DirEntry *parent, const char *name) {
    DirEntry folder;

    return isNewName(drive, parent, name) &&
           (makeFolder(drive, parent, name, &folder) ||
            fail("Unable to create this folder. The drive may be full or write\n           protected, or it can't have a folder of that name:", name));
}

// Nothing is copied if one of them can't be.
bool copyFiles(const Drive *from, const DirEntry *files, const int count, const Drive *to, const DirEntry *toFolder, ProgressFunction showProgress) {
    bool result = true;

    for (int i = 0; i < count && result; i++) {
        result = isNewName(to, toFolder, files[i].name);
    }
    result = result && startOperation(from, files, count, from == to ? toFolder->start : 0, showProgress);
    for (int i = 0; i < count && result; i++) {
        result = copyTree(&files[i], to, toFolder);
    }
    return result;
}

static bool deleteTree(const DirEntry *parent, const DirEntry *file) {
    const Drive *drive = operation.drive;
    DirEntry    *entries;
    int          count;
    bool         result = true;

    if (showProgress(file->name) == false) {
        return fail("Cancelled. This one wasn't deleted:", file->name);
    }
    if (file->isDirectory) {
        entries = readWholeFolder(file, &count);
        if (entries == NULL) {
            return false;
        }
        for (int i = 0; i < count && result; i++) {
            result = deleteTree(file, &entries[i]);
        }
        free(entries);
        if (result == false) {
            return false;
        }
    } else {
        operation.done += file->size;
    }

    result = drive->partition != NULL ? FATXDelete(drive->partition, parent->start, file) : FATDelete(drive->volume, parent, file);
    return result || fail("Unable to delete this one. The drive may be write protected:", file->name);
}

bool deleteFiles(const Drive *drive, const DirEntry *parent, const DirEntry *files, const int count, ProgressFunction showProgress) {
    bool result = startOperation(drive, files, count, 0, showProgress);

    for (int i = 0; i < count && result; i++) {
        result = deleteTree(parent, &files[i]);
    }
    return result;
}
