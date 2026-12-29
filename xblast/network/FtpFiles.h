// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef NETWORK_FTPFILES_H_
#define NETWORK_FTPFILES_H_

// The files the FTP server gives access to. "/" has a folder for each drive: "/C", "/E", "/F" and "/G".

#include "BootFATX.h"
#include <stdbool.h>
#include <stdint.h>

#define FTP_PATH_MAX   512
#define FTP_MAX_DRIVES 4

typedef struct {
    FATXPartition* partition; // NULL for "/"
    int            folder;    // First cluster of the folder it's in, 0 for "/" and the drives
    char           name[DIRENTRY_NAME_MAX + 1];
    bool           exists; // Then entry is set
    DirEntry       entry;
} FtpFile;

void      ftpOpenDrives(void);
void      ftpCloseDrives(void);

// The full path of something, without "." and "..". Returns false if it's too long. path has room for FTP_PATH_MAX.
bool      ftpMakePath(char* path, const char* currentPath, const char* relativePath);

// Returns false if the folder it would be in doesn't exist, or can't be read.
bool      ftpFind(const char* path, FtpFile* file);

// Everything in a folder, to be freed. Returns NULL if it can't be read.
DirEntry* ftpReadFolder(const FtpFile* folder, int* count);

#endif /* NETWORK_FTPFILES_H_ */
