// SPDX-License-Identifier: GPL-2.0-or-later

#include "FtpFiles.h"
#include "BootIde.h"
#include "string.h"
#include <stdlib.h>

static const char     letters[FTP_MAX_DRIVES] = {'C', 'E', 'F', 'G'};

// Shared by all the clients, there's a cache in them
static FATXPartition* drives[FTP_MAX_DRIVES];

void                  ftpOpenDrives(void) {
    ftpCloseDrives();
    if (tsaHarddiskInfo[0].m_fDriveExists == 0 || tsaHarddiskInfo[0].m_fAtapi) {
        return;
    }
    for (int i = 0; i < FTP_MAX_DRIVES; i++) {
        drives[i] = FATXOpenDrive(0, letters[i]);
    }
}

void ftpCloseDrives(void) {
    for (int i = 0; i < FTP_MAX_DRIVES; i++) {
        CloseFATXPartition(drives[i]);
        drives[i] = NULL;
    }
}

bool ftpMakePath(char* path, const char* currentPath, const char* relativePath) {
    const char* next   = relativePath;
    uint32_t    length = 0;

    if (relativePath[0] != '/' && strcmp(currentPath, "/") != 0) {
        length = strlen(currentPath);
        memcpy(path, currentPath, length);
    }

    while (*next != '\0') {
        uint32_t nameLength = 0;

        while (next[nameLength] != '\0' && next[nameLength] != '/') {
            nameLength++;
        }
        if (nameLength == 2 && next[0] == '.' && next[1] == '.') {
            while (length > 0 && path[--length] != '/')
                ;
        } else if (nameLength != 0 && (nameLength != 1 || next[0] != '.')) {
            if (length + 1 + nameLength >= FTP_PATH_MAX) {
                return false;
            }
            path[length++] = '/';
            memcpy(&path[length], next, nameLength);
            length += nameLength;
        }
        next += nameLength;
        if (*next == '/') {
            next++;
        }
    }

    if (length == 0) {
        path[length++] = '/';
    }
    path[length] = '\0';
    return true;
}

static void setFolder(DirEntry* entry, const char* name, const uint32_t start) {
    memset(entry, 0, sizeof(*entry));
    strcpy(entry->name, name);
    entry->isDirectory = true;
    entry->start       = start;
}

static bool findDrive(FtpFile* file) {
    for (int i = 0; i < FTP_MAX_DRIVES; i++) {
        if (drives[i] != NULL && file->name[1] == '\0' && (file->name[0] & ~0x20) == letters[i]) {
            file->partition = drives[i];
            setFolder(&file->entry, file->name, FATX_ROOT_FAT_CLUSTER);
            return true;
        }
    }
    return false;
}

bool ftpFind(const char* path, FtpFile* file) {
    memset(file, 0, sizeof(*file));
    setFolder(&file->entry, "/", 0);
    file->exists = true;

    // From one folder to the next
    while (*path == '/' && path[1] != '\0') {
        uint32_t length = 0;

        path++;
        while (path[length] != '\0' && path[length] != '/') {
            length++;
        }
        if (file->exists == false || file->entry.isDirectory == false || length > DIRENTRY_NAME_MAX) {
            return false;
        }
        memcpy(file->name, path, length);
        file->name[length] = '\0';
        path += length;

        if (file->partition == NULL) {
            if (findDrive(file) == false) {
                return false;
            }
        } else {
            int found;

            file->folder = file->entry.start;
            found        = FATXFind(file->partition, file->folder, file->name, &file->entry);
            if (found == -1) {
                return false;
            }
            file->exists = found;
        }
    }
    return true;
}

DirEntry* ftpReadFolder(const FtpFile* folder, int* count) {
    DirEntry* entries = malloc(FATX_MAX_FILES_FOLDER * sizeof(DirEntry));

    if (entries == NULL) {
        return NULL;
    }
    *count = 0;
    if (folder->partition != NULL) {
        *count = FATXReadDir(folder->partition, folder->entry.start, entries, FATX_MAX_FILES_FOLDER);
    } else {
        for (int i = 0; i < FTP_MAX_DRIVES; i++) {
            if (drives[i] != NULL) {
                const char name[2] = {letters[i], '\0'};

                setFolder(&entries[(*count)++], name, FATX_ROOT_FAT_CLUSTER);
            }
        }
    }
    if (*count < 0) {
        free(entries);
        return NULL;
    }
    return entries;
}
