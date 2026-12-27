/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************

    2004-07-22 "Edgar Hucek"<hostmaster@ed-soft.at>  Created
*/

#include "BootIde.h"
#include "iso_fs.h"
#include "lib/time/timeManagement.h"
#include "stdlib.h"
#include "string.h"

#define ISO_FIRST_DESCRIPTOR   16
#define ISO_MAX_DESCRIPTORS    16
#define ISO_MAX_FOLDER_SECTORS 1024
#define ISO_RECORD_HEADER_SIZE 33

// Every multi-byte value used here is stored in little endian first.
static uint32_t readDword(const char *field) {
    uint32_t value;
    memcpy(&value, field, sizeof(value));
    return value;
}

static bool isJoliet(const struct iso_supplementary_descriptor *descriptor) {
    return descriptor->escape[0] == '%' && descriptor->escape[1] == '/' &&
           (descriptor->escape[2] == '@' || descriptor->escape[2] == 'C' || descriptor->escape[2] == 'E');
}

// Look for the file system of the disc. Joliet is used if it's there, for its long file names.
bool ISOOpenDisc(const int driveId, ISODisc *disc) {
    struct iso_supplementary_descriptor *descriptor = malloc(ISO_BLOCKSIZE);
    bool                                 found      = false;

    if (descriptor == NULL) {
        return false;
    }

    for (int i = 0; i < ISO_MAX_DESCRIPTORS; i++) {
        if (BootIdeReadSector(driveId, descriptor, ISO_FIRST_DESCRIPTOR + i, 0, ISO_BLOCKSIZE) ||
            memcmp(descriptor->id, ISO_STANDARD_ID, sizeof(descriptor->id)) != 0 ||
            (unsigned char)descriptor->type[0] == ISO_VD_END) {
            break;
        }

        if ((descriptor->type[0] == ISO_VD_PRIMARY && found == false) ||
            (descriptor->type[0] == ISO_VD_SUPPLEMENTARY && isJoliet(descriptor))) {
            const struct iso_directory_record *root = (const struct iso_directory_record *)descriptor->root_directory_record;

            memset(&disc->root, 0, sizeof(disc->root));
            disc->root.isDirectory = true;
            disc->root.start       = readDword(root->extent) + (unsigned char)root->ext_attr_length[0];
            disc->root.size        = readDword(root->size);
            disc->driveId          = driveId;
            disc->joliet           = descriptor->type[0] == ISO_VD_SUPPLEMENTARY;
            disc->descriptorSector = ISO_FIRST_DESCRIPTOR + i;
            memcpy(disc->descriptor, descriptor, ISO_BLOCKSIZE);
            found = true;
        }
    }

    free(descriptor);
    return found;
}

// The positions of files are only good for the disc they were read from. Check that it's still in the drive.
bool ISOIsSameDisc(const ISODisc *disc) {
    unsigned char *descriptor = malloc(ISO_BLOCKSIZE);
    bool           same       = false;

    if (descriptor == NULL) {
        return false;
    }

    // The first commands fail after the tray was opened.
    for (int i = 0; i < 16; i++) {
        if (BootIdeReadSector(disc->driveId, descriptor, disc->descriptorSector, 0, ISO_BLOCKSIZE) == 0) {
            same = memcmp(descriptor, disc->descriptor, ISO_BLOCKSIZE) == 0;
            break;
        }
        wait_ms(250);
    }

    free(descriptor);
    return same;
}

static void copyName(const ISODisc *disc, const struct iso_directory_record *record, char *name) {
    const unsigned int step   = disc->joliet ? 2 : 1; // Joliet names are in big endian UCS-2
    unsigned int       length = 0;
    unsigned int       end;

    for (unsigned int i = 0; i + step <= record->name_len[0] && length < DIRENTRY_NAME_MAX; i += step) {
        name[length++] = (step == 2 && record->name[i] != 0) ? '?' : record->name[i + step - 1];
    }
    name[length] = '\0';

    // Drop the version number, ";1" most of the time.
    for (end = length; end > 0 && name[end - 1] >= '0' && name[end - 1] <= '9'; end--)
        ;
    if (end > 1 && end < length && name[end - 1] == ';') {
        length = end - 1;
        // Files without extension still have a dot.
        if (length > 1 && name[length - 1] == '.') {
            length--;
        }
        name[length] = '\0';
    }
}

// List the files and folders of a folder, in the order they are on disc. Returns how many, or -1 if it can't be read.
int ISOReadDir(const ISODisc *disc, const DirEntry *folder, DirEntry *entries, int maxEntries) {
    const uint32_t sectors = folder->size / ISO_BLOCKSIZE + (folder->size % ISO_BLOCKSIZE != 0);
    char          *buffer;
    int            count = 0;

    if (sectors > ISO_MAX_FOLDER_SECTORS) {
        return -1;
    }

    buffer = malloc(ISO_BLOCKSIZE);
    if (buffer == NULL) {
        return -1;
    }

    for (uint32_t i = 0; i < sectors; i++) {
        unsigned int offset = 0;

        if (BootIdeReadSector(disc->driveId, buffer, (uint64_t)folder->start + i, 0, ISO_BLOCKSIZE)) {
            free(buffer);
            return -1;
        }

        // Records never cross a sector, what remains is filled with 0.
        while (offset + ISO_RECORD_HEADER_SIZE < ISO_BLOCKSIZE && count < maxEntries) {
            const struct iso_directory_record *record = (const struct iso_directory_record *)&buffer[offset];
            const unsigned int                 length = (unsigned char)record->length[0];

            if (length < ISO_RECORD_HEADER_SIZE + record->name_len[0] || offset + length > ISO_BLOCKSIZE || record->name_len[0] == 0) {
                break;
            }
            offset += length;

            // The folder itself and its parent
            if (record->name_len[0] == 1 && (record->name[0] == 0 || record->name[0] == 1)) {
                continue;
            }

            copyName(disc, record, entries[count].name);
            entries[count].isDirectory = (record->flags[0] & IS_DIR) != 0;
            entries[count].start       = readDword(record->extent) + (unsigned char)record->ext_attr_length[0];
            entries[count].size        = readDword(record->size);
            count++;
        }
    }

    free(buffer);
    return count;
}

// Read a whole file. buffer must be able to hold file->size bytes.
bool ISOReadFile(const ISODisc *disc, const DirEntry *file, unsigned char *buffer) {
    unsigned char *sectorData = malloc(ISO_BLOCKSIZE);
    uint64_t       sector     = file->start;
    uint32_t       remaining  = file->size;

    if (sectorData == NULL) {
        return false;
    }

    while (remaining > 0) {
        const uint32_t chunk = (remaining < ISO_BLOCKSIZE) ? remaining : ISO_BLOCKSIZE;

        if (BootIdeReadSector(disc->driveId, sectorData, sector++, 0, ISO_BLOCKSIZE)) {
            // Never report a partially read file as good, it could end up in flash.
            free(sectorData);
            return false;
        }
        memcpy(buffer, sectorData, chunk);
        buffer += chunk;
        remaining -= chunk;
    }

    free(sectorData);
    return true;
}
