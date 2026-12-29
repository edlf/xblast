// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef NETWORK_FTPFILES_H_
#define NETWORK_FTPFILES_H_

// The files the FTP server gives access to. "/" has a folder for each drive: "/C", "/E", "/F" and "/G", the
// cache drives "/X", "/Y" and "/Z", then "/usb0" and so on.

#include "Drive.h"
#include <stdbool.h>
#include <stdint.h>

#define FTP_PATH_MAX 512

typedef struct {
    const Drive* drive;     // NULL for "/"
    bool         isInDrive; // "/" and the drives themselves can't be changed
    DirEntry     folder;    // The one it's in
    char         name[DIRENTRY_NAME_MAX + 1];
    bool         exists; // Then entry is set
    DirEntry     entry;
} FtpFile;

void         ftpOpenDrives(void); // USB drives are opened once they are used
void         ftpCloseDrives(void);
const Drive* ftpFindGoneDrive(void); // An open USB drive that was unplugged, or NULL. It has to be closed.
void         ftpCloseDrive(const Drive* drive);

// In bytes. It has to be counted once for each drive. That takes several calls of ftpCountFreeSpace() on big ones, it's
// not known until then.
bool         ftpGetFreeSpace(const Drive* drive, uint64_t* size);
void         ftpCountFreeSpace(void); // A small part, when there's nothing else to do

bool         ftpIsSameName(const char* a, const char* b);

// The full path of something, without "." and "..". Returns false if it's too long. path has room for FTP_PATH_MAX.
bool         ftpMakePath(char* path, const char* currentPath, const char* relativePath);

// Returns false if the folder it would be in doesn't exist, or can't be read. Also if it can't be told apart from another one.
bool         ftpFind(const char* path, FtpFile* file);

// Everything in a folder, to be freed. Returns NULL if it can't be read.
DirEntry*    ftpReadFolder(const FtpFile* folder, int* count);

#endif /* NETWORK_FTPFILES_H_ */
