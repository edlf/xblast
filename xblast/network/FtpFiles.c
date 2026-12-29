// SPDX-License-Identifier: GPL-2.0-or-later

#include "FtpFiles.h"
#include "BootIde.h"
#include "sortHelpers.h"
#include "string.h"
#include <stdlib.h>

#define HDD_DRIVES 7
#define MAX_DRIVES (HDD_DRIVES + USB_STORAGE_MAX_DRIVES)

// Bytes of the table to read at once. Nothing else is done in the meantime, USB drives read about 1MB per second.
#define COUNT_LENGTH_NEEDED 131072 // Enough for C, the cache drives and most USB drives
#define COUNT_LENGTH_IDLE   4096

// Same, hard drives are a lot faster
#define HDD_COUNT_LENGTH_NEEDED 1048576
#define HDD_COUNT_LENGTH_IDLE   65536

static const char* const names[MAX_DRIVES] = {"C", "E", "F", "G", "X", "Y", "Z", "usb0", "usb1", "usb2", "usb3", "usb4", "usb5", "usb6", "usb7"};

// Shared by all the clients, there's a cache in them
static Drive             drives[MAX_DRIVES];
static bool              cantCount[MAX_DRIVES]; // Their free space, it failed

void                     ftpOpenDrives(void) {
    ftpCloseDrives();
    if (isHardDrive(0) == false) {
        return;
    }
    for (int i = 0; i < HDD_DRIVES; i++) {
        driveSetPartition(&drives[i], FATXOpenDrive(0, names[i][0]), names[i]);
    }
}

void ftpCloseDrives(void) {
    for (int i = 0; i < MAX_DRIVES; i++) {
        ftpCloseDrive(&drives[i]);
    }
}

const Drive* ftpFindGoneDrive(void) {
    for (int i = HDD_DRIVES; i < MAX_DRIVES; i++) {
        if (driveIsOpen(&drives[i]) && UsbStorageIsOpen(i - HDD_DRIVES) == false) {
            return &drives[i];
        }
    }
    return NULL;
}

void ftpCloseDrive(const Drive* drive) {
    driveClose(&drives[drive - drives]);
    cantCount[drive - drives] = false;
}

// Returns true if it's known
static bool countDrive(const int index, const uint32_t maxLength, uint64_t* size) {
    int result;

    if (driveIsOpen(&drives[index]) == false || cantCount[index]) {
        return false;
    }
    result           = driveGetFreeSpace(&drives[index], maxLength, size);
    cantCount[index] = result == -1; // Not again and again, a drive that fails can be slow
    return result == 1;
}

bool ftpGetFreeSpace(const Drive* drive, uint64_t* size) {
    const int index = drive - drives;

    return countDrive(index, index < HDD_DRIVES ? HDD_COUNT_LENGTH_NEEDED : COUNT_LENGTH_NEEDED, size);
}

void ftpCountFreeSpace(void) {
    uint64_t ignored;

    for (int i = 0; i < MAX_DRIVES; i++) {
        const uint32_t maxLength = i < HDD_DRIVES ? HDD_COUNT_LENGTH_IDLE : COUNT_LENGTH_IDLE;

        if (driveIsOpen(&drives[i]) && cantCount[i] == false && countDrive(i, maxLength, &ignored) == false) {
            return; // The next part, or the next drive, comes later
        }
    }
}

static bool openDrive(const int index) {
    const uint32_t   usbDrive = index - HDD_DRIVES;
    USB_STORAGE_INFO info;

    if (driveIsOpen(&drives[index])) {
        return true;
    }
    return index >= HDD_DRIVES && UsbStorageIsAttached(usbDrive) && UsbStorageOpen(usbDrive, &info) == 0 &&
           driveOpenUSB(&drives[index], usbDrive, &info, names[index]);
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

// It's the same in upper and lower case.
bool ftpIsSameName(const char* a, const char* b) {
    return strlen(a) == strlen(b) && _strncasecmp(a, b, strlen(a)) == 0;
}

static void setFolder(DirEntry* entry, const char* name) {
    memset(entry, 0, sizeof(*entry));
    strcpy(entry->name, name);
    entry->isDirectory = true;
}

static bool findDrive(FtpFile* file) {
    for (int i = 0; i < MAX_DRIVES; i++) {
        if (ftpIsSameName(file->name, names[i])) {
            if (openDrive(i) == false) {
                return false;
            }
            file->drive = &drives[i];
            file->entry = drives[i].root;
            return true;
        }
    }
    return false;
}

static DirEntry* readFolder(const Drive* drive, const DirEntry* folder, int* count) {
    // FATX folders can't have more. FAT ones can, that's rare.
    for (int max = FATX_MAX_FILES_FOLDER + 1;; max *= 2) {
        DirEntry* entries = malloc(max * sizeof(DirEntry));

        if (entries == NULL) {
            return NULL;
        }
        *count = driveReadFolder(drive, folder, entries, max);
        if (*count >= 0 && *count < max) {
            return entries;
        }
        free(entries);
        if (*count < 0) {
            return NULL;
        }
    }
}

// Long names on FAT are cut, and characters that can't be shown are a '?'. Two files can end up with the same name then.
static bool isOnlyOne(const FtpFile* file) {
    DirEntry* entries;
    int       count, same = 0;

    if (strlen(file->name) < DIRENTRY_NAME_MAX && strchr(file->name, '?') == NULL) {
        return true;
    }
    entries = readFolder(file->drive, &file->folder, &count);
    if (entries == NULL) {
        return false;
    }
    for (int i = 0; i < count; i++) {
        same += ftpIsSameName(entries[i].name, file->name);
    }
    free(entries);
    return same == 1;
}

bool ftpFind(const char* path, FtpFile* file) {
    memset(file, 0, sizeof(*file));
    setFolder(&file->entry, "/");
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

        if (file->drive == NULL) {
            if (findDrive(file) == false) {
                return false;
            }
        } else {
            int found;

            file->isInDrive = true;
            file->folder    = file->entry;
            found           = driveFind(file->drive, &file->folder, file->name, &file->entry);
            // FAT also finds files by their short name, like NAME~1.BIN. That would give them two paths.
            if (found == -1 || (found == 1 && (ftpIsSameName(file->entry.name, file->name) == false || isOnlyOne(file) == false))) {
                return false;
            }
            file->exists = found;
        }
    }
    return true;
}

DirEntry* ftpReadFolder(const FtpFile* folder, int* count) {
    DirEntry* entries;

    if (folder->drive != NULL) {
        return readFolder(folder->drive, &folder->entry, count);
    }
    entries = malloc(MAX_DRIVES * sizeof(DirEntry));
    *count  = 0;
    for (int i = 0; i < MAX_DRIVES && entries != NULL; i++) {
        if (i < HDD_DRIVES ? driveIsOpen(&drives[i]) : UsbStorageIsAttached(i - HDD_DRIVES)) {
            setFolder(&entries[(*count)++], names[i]);
        }
    }
    return entries;
}
