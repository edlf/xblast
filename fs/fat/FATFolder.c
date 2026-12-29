// SPDX-License-Identifier: GPL-2.0-or-later

// Folder entries of FAT and exFAT

#include "FATInternal.h"
#include "sortHelpers.h"
#include "stdlib.h"
#include "string.h"

#define FAT_MAX_FOLDER_SIZE (65536 * FAT_ENTRY_SIZE)

// First byte of an entry. The first one is the same on exFAT.
#define FAT_ENTRY_END     0x00 // Nothing after this one
#define FAT_ENTRY_DELETED 0xE5
#define FAT_ENTRY_E5      0x05 // Stands for a real 0xE5

#define FAT_ATTR_LONG_NAME 0x0F
#define FAT_ATTR_MASK      0x3F

// Windows doesn't store a long name when only the case is missing
#define FAT_CASE_LOWER_NAME      0x08
#define FAT_CASE_LOWER_EXTENSION 0x10

#define FAT_LONG_NAME_LAST  0x40
#define FAT_LONG_NAME_CHARS 13 // In each entry

#define FAT_MAX_TAIL 999999 // Of a short name like N~999999.BIN

#define EXFAT_ENTRY_IN_USE    0x80
#define EXFAT_ENTRY_SECONDARY 0xC0 // Belongs to the entry before it
#define EXFAT_ENTRY_BITMAP    0x81
#define EXFAT_ENTRY_FILE      0x85
#define EXFAT_ENTRY_STREAM    0xC0
#define EXFAT_ENTRY_NAME      0xC1
#define EXFAT_NAME_CHARS      15 // In each entry

#define EXFAT_BITMAP_SECOND    0x01
#define EXFAT_STREAM_ALLOCATED 0x01
#define EXFAT_STREAM_NO_CHAIN  0x02 // The clusters follow each other, the table isn't used

// 1 January 2000, there's no way to know the real one
#define FAT_DATE (FAT_YEAR_2000 | 1 << 5 | 1)

// FAT counts the years since 1980 and DirEntry since 2000, the rest is the same.
#define FAT_YEAR_2000 (20 << 9)

#define EXFAT_OFFSET_UTC 0x80

typedef struct {
    uint8_t  name[11];
    uint8_t  attributes;
    uint8_t  nameCase;
    uint8_t  creationTenths;
    uint16_t creationTime;
    uint16_t creationDate;
    uint16_t accessDate;
    uint16_t firstClusterHigh; // FAT32 only
    uint16_t updateTime;
    uint16_t updateDate;
    uint16_t firstCluster;
    uint32_t size;
} __attribute__((packed)) FATDirEntry;

typedef struct {
    uint8_t  order;
    uint16_t name1[5];
    uint8_t  attributes;
    uint8_t  type;
    uint8_t  checksum; // Of the short name it belongs to
    uint16_t name2[6];
    uint16_t firstCluster;
    uint16_t name3[2];
} __attribute__((packed)) FATLongNameEntry;

typedef struct {
    uint8_t  type;
    uint8_t  flags;
    uint8_t  reserved[18];
    uint32_t firstCluster;
    uint64_t size;
} __attribute__((packed)) ExFATBitmapEntry;

typedef struct {
    uint8_t  type;
    uint8_t  secondaryCount;
    uint16_t checksum; // Of the whole set
    uint16_t attributes;
    uint16_t reserved;
    uint32_t creationTime;
    uint32_t updateTime;
    uint32_t accessTime;
    uint8_t  creationHundredths;
    uint8_t  updateHundredths;
    uint8_t  creationOffset; // Of the time zone
    uint8_t  updateOffset;
    uint8_t  accessOffset;
    uint8_t  more[7];
} __attribute__((packed)) ExFATFileEntry;

typedef struct {
    uint8_t  type;
    uint8_t  flags;
    uint8_t  reserved1;
    uint8_t  nameLength;
    uint16_t nameHash;
    uint16_t reserved2;
    uint64_t writtenSize;
    uint32_t reserved3;
    uint32_t firstCluster;
    uint64_t size;
} __attribute__((packed)) ExFATStreamEntry;

typedef struct {
    uint8_t  type;
    uint8_t  flags;
    uint16_t name[EXFAT_NAME_CHARS];
} __attribute__((packed)) ExFATNameEntry;

// Reading the entries of a folder, one by one

typedef struct {
    FATVolume* volume;
    DirEntry   folder;
    uint32_t   cluster; // 0 for the root of FAT12 and FAT16, it isn't made of clusters
    uint32_t   areaSize;
    uint32_t   offset;    // Of the next entry
    uint32_t   remaining; // That the folder can still have. Stops on a chain that loops too.
    uint32_t   size;      // What was read
    bool       isContiguous;
    bool       hasFailed;
    bool       isEnd;   // There's nothing after what was read
    uint64_t   address; // Of the last entry
} FolderReader;

static bool openFolderAsItWas(FolderReader* reader, FATVolume* volume, const DirEntry* folder) {
    const bool isFixedRoot = folder->start == 0 && volume->entryBits != 32;

    if (isFixedRoot == false && fatIsCluster(volume, folder->start) == false) {
        return false;
    }
    memset(reader, 0, sizeof(*reader));
    reader->volume       = volume;
    reader->folder       = *folder;
    reader->cluster      = folder->start;
    reader->areaSize     = isFixedRoot ? volume->rootSize : volume->clusterSize;
    reader->remaining    = isFixedRoot ? volume->rootSize : FAT_MAX_FOLDER_SIZE;
    reader->isContiguous = folder->isContiguous;
    if (folder->isContiguous && folder->size < reader->remaining) {
        reader->remaining = folder->size;
    }
    return true;
}

// A folder that isn't chained gets chained once it grows. What's known about it may be from before that.
static bool openFolder(FolderReader* reader, FATVolume* volume, const DirEntry* folder) {
    FATEntrySet ignored;
    DirEntry    current;

    if (folder->isContiguous == false) {
        return openFolderAsItWas(reader, volume, folder);
    }
    return fatFindFolderEntrySet(volume, folder, &ignored, &current) && openFolderAsItWas(reader, volume, &current);
}

// Returns NULL at the end, or if it can't be read.
static const uint8_t* nextEntry(FolderReader* reader) {
    FATVolume* volume = reader->volume;

    if (reader->offset == reader->areaSize && reader->cluster != 0 && reader->isContiguous == false) {
        uint32_t next;

        if (fatGetNextCluster(volume, reader->cluster, &next) == false) {
            reader->hasFailed = true;
            return NULL;
        }
        if (fatIsCluster(volume, next) == false) {
            reader->isEnd = true;
            return NULL;
        }
        reader->cluster = next;
        reader->offset  = 0;
    }
    if (reader->remaining < FAT_ENTRY_SIZE) {
        reader->isEnd = reader->cluster == 0 || reader->isContiguous;
        return NULL;
    }
    if (reader->offset == reader->areaSize) {
        reader->cluster++;
        reader->offset = 0;
        if (fatIsCluster(volume, reader->cluster) == false) {
            reader->hasFailed = true;
            return NULL;
        }
    }

    reader->address = (reader->cluster == 0 ? volume->rootAddress : fatClusterAddress(volume, reader->cluster)) + reader->offset;
    if (reader->offset % FAT_PART_SIZE == 0) {
        const uint32_t length = reader->areaSize - reader->offset < FAT_PART_SIZE ? reader->areaSize - reader->offset : FAT_PART_SIZE;

        if (UsbStorageReadBytes(volume->usbDrive, reader->address, length, volume->folderPart) != 0) {
            reader->hasFailed = true;
            return NULL;
        }
    }
    reader->offset += FAT_ENTRY_SIZE;
    reader->remaining -= FAT_ENTRY_SIZE;
    reader->size += FAT_ENTRY_SIZE;
    return &volume->folderPart[(reader->offset - FAT_ENTRY_SIZE) % FAT_PART_SIZE];
}

// Finding out what the entries mean. A file has several of them, for its name.

typedef struct {
    char     longName[DIRENTRY_NAME_MAX + 1];
    char     shortName[13]; // Empty on exFAT
    uint8_t  attributes;

    // FAT: the long name comes before the file, last part first.
    uint8_t  next; // Expected order of the next part, 0 when the name is complete
    uint8_t  checksum;
    bool     isLongNameValid;

    // exFAT: the file, then its size and place, then its name.
    uint32_t position; // In the set
    uint32_t missing;  // Entries of the set that weren't read yet
    uint32_t nameLength, nameRead;
    uint16_t sum, expectedSum;
    DirEntry file;
} EntryParser;

static void addNamePart(EntryParser* parser, uint32_t position, const uint16_t* characters, uint32_t count) {
    for (; count > 0 && *characters != 0; count--, characters++, position++) {
        if (position < DIRENTRY_NAME_MAX) {
            parser->longName[position] = *characters > 0xFF ? '?' : *characters;
        }
    }
}

static uint8_t shortNameChecksum(const uint8_t* name) {
    uint8_t sum = 0;

    for (int i = 0; i < 11; i++) {
        sum = (sum >> 1 | sum << 7) + name[i];
    }
    return sum;
}

static void parseLongNameEntry(EntryParser* parser, const FATLongNameEntry* entry) {
    uint8_t  order = entry->order;
    uint16_t characters[FAT_LONG_NAME_CHARS];

    if (order & FAT_LONG_NAME_LAST) {
        order &= ~FAT_LONG_NAME_LAST;
        memset(parser->longName, 0, sizeof(parser->longName));
        parser->next            = order;
        parser->checksum        = entry->checksum;
        parser->isLongNameValid = order != 0;
    }
    if (parser->isLongNameValid == false || parser->next == 0 || order != parser->next || entry->checksum != parser->checksum) {
        parser->isLongNameValid = false;
        return;
    }
    parser->next--;

    memcpy(&characters[0], entry->name1, sizeof(entry->name1));
    memcpy(&characters[5], entry->name2, sizeof(entry->name2));
    memcpy(&characters[11], entry->name3, sizeof(entry->name3));
    addNamePart(parser, parser->next * FAT_LONG_NAME_CHARS, characters, FAT_LONG_NAME_CHARS);
}

static char* addShortNamePart(char* name, const uint8_t* part, int length, const bool isLowerCase) {
    while (length > 0 && part[length - 1] == ' ') {
        length--;
    }
    for (int i = 0; i < length; i++) {
        const uint8_t character = part[i];

        if (character >= 0x80 || character == FAT_ENTRY_E5) {
            *name++ = '?';
        } else {
            *name++ = (isLowerCase && character >= 'A' && character <= 'Z') ? character + 'a' - 'A' : character;
        }
    }
    return name;
}

static void copyShortName(char* name, const FATDirEntry* entry) {
    char* end = addShortNamePart(name, entry->name, 8, entry->nameCase & FAT_CASE_LOWER_NAME);

    if (entry->name[8] != ' ') {
        *end++ = '.';
        end    = addShortNamePart(end, &entry->name[8], 3, entry->nameCase & FAT_CASE_LOWER_EXTENSION);
    }
    *end = '\0';
}

static void setDate(DirEntry* file, const uint16_t date, const uint16_t time) {
    if (date >= FAT_YEAR_2000) {
        file->date = date - FAT_YEAR_2000;
        file->time = time;
    }
}

static bool parseFATEntry(const FATVolume* volume, EntryParser* parser, const FATDirEntry* entry, DirEntry* result) {
    bool hasLongName;

    if (entry->name[0] == FAT_ENTRY_DELETED) {
        parser->isLongNameValid = false;
        return false;
    }
    if ((entry->attributes & FAT_ATTR_MASK) == FAT_ATTR_LONG_NAME) {
        parseLongNameEntry(parser, (const FATLongNameEntry*)entry);
        return false;
    }

    // Long names are left behind by what doesn't know about them.
    hasLongName             = parser->isLongNameValid && parser->next == 0 && parser->checksum == shortNameChecksum(entry->name) && parser->longName[0] != '\0';
    parser->isLongNameValid = false;

    // The folder itself and its parent start with a dot.
    if ((entry->attributes & FAT_ATTR_LABEL) || entry->name[0] == '.') {
        return false;
    }

    copyShortName(parser->shortName, entry);
    parser->attributes = entry->attributes;

    memset(result, 0, sizeof(*result));
    strcpy(result->name, hasLongName ? parser->longName : parser->shortName);
    result->isDirectory = (entry->attributes & FAT_ATTR_DIRECTORY) != 0;
    result->start       = entry->firstCluster;
    if (volume->entryBits == 32) {
        result->start |= (uint32_t)entry->firstClusterHigh << 16;
    }
    result->size = result->isDirectory ? 0 : entry->size;
    setDate(result, entry->updateDate, entry->updateTime);
    return true;
}

static uint16_t addToSum(uint16_t sum, const uint8_t value) {
    return (sum >> 1 | sum << 15) + value;
}

// Of a whole entry. The first one has the checksum itself, it's left out.
static uint16_t addEntryToSum(uint16_t sum, const uint8_t* entry) {
    for (int i = 0; i < FAT_ENTRY_SIZE; i++) {
        if (entry[0] != EXFAT_ENTRY_FILE || (i != 2 && i != 3)) {
            sum = addToSum(sum, entry[i]);
        }
    }
    return sum;
}

static uint32_t limitSize(const uint64_t size) {
    return size > 0xffffffff ? 0xffffffff : size; // Nothing that big can be used anyway
}

static bool parseExFATEntry(EntryParser* parser, const uint8_t* entry, DirEntry* result) {
    if (entry[0] == EXFAT_ENTRY_FILE) {
        const ExFATFileEntry* file = (const ExFATFileEntry*)entry;

        memset(parser, 0, sizeof(*parser));
        parser->missing          = file->secondaryCount;
        parser->expectedSum      = file->checksum;
        parser->sum              = addEntryToSum(0, entry);
        parser->attributes       = file->attributes;
        parser->file.isDirectory = (file->attributes & FAT_ATTR_DIRECTORY) != 0;
        setDate(&parser->file, file->updateTime >> 16, file->updateTime);
        return false;
    }
    if (parser->missing == 0 || (entry[0] & EXFAT_ENTRY_SECONDARY) != EXFAT_ENTRY_SECONDARY) {
        parser->missing = 0;
        return false;
    }

    parser->sum = addEntryToSum(parser->sum, entry);
    parser->position++;
    parser->missing--;
    if (parser->position == 1) {
        const ExFATStreamEntry* stream = (const ExFATStreamEntry*)entry;

        if (stream->type != EXFAT_ENTRY_STREAM) {
            parser->missing = 0;
            return false;
        }
        parser->nameLength        = stream->nameLength;
        parser->file.isContiguous = (stream->flags & EXFAT_STREAM_NO_CHAIN) != 0;
        parser->file.start        = stream->firstCluster;
        parser->file.size         = limitSize(stream->size);
        if (stream->writtenSize < stream->size && parser->file.isDirectory == false) {
            parser->file.unwritten = parser->file.size - (stream->writtenSize < parser->file.size ? (uint32_t)stream->writtenSize : parser->file.size);
        }
    } else if (entry[0] == EXFAT_ENTRY_NAME) {
        const uint32_t left  = parser->nameLength - parser->nameRead;
        const uint32_t count = left < EXFAT_NAME_CHARS ? left : EXFAT_NAME_CHARS;

        addNamePart(parser, parser->nameRead, ((const ExFATNameEntry*)entry)->name, count);
        parser->nameRead += count;
    }

    if (parser->missing > 0 || parser->sum != parser->expectedSum || parser->nameLength == 0 || parser->nameRead != parser->nameLength) {
        return false;
    }
    *result = parser->file;
    strcpy(result->name, parser->longName);
    return true;
}

// Returns true once a file or a folder is complete.
static bool parseEntry(const FolderReader* reader, EntryParser* parser, const uint8_t* entry, DirEntry* result) {
    if (reader->volume->isExFAT == false) {
        return parseFATEntry(reader->volume, parser, (const FATDirEntry*)entry, result);
    }
    if (parseExFATEntry(parser, entry, result) == false) {
        return false;
    }
    result->parent.start        = reader->folder.start;
    result->parent.size         = reader->folder.size;
    result->parent.isContiguous = reader->folder.isContiguous;
    return true;
}

// List the files and folders of a folder, in the order they are on disk. Returns how many, or -1 if it can't be read.
int FATReadDir(FATVolume* volume, const DirEntry* folder, DirEntry* entries, int maxEntries) {
    const uint8_t* entry;
    FolderReader   reader;
    EntryParser    parser;
    int            count = 0;

    if (openFolder(&reader, volume, folder) == false) {
        return -1;
    }
    memset(&parser, 0, sizeof(parser));

    while (count < maxEntries && (entry = nextEntry(&reader)) != NULL && entry[0] != FAT_ENTRY_END) {
        // Hidden ones are left by Windows and macOS on every drive.
        if (parseEntry(&reader, &parser, entry, &entries[count]) && (volume->showHidden || (parser.attributes & FAT_ATTR_HIDDEN) == 0)) {
            count++;
        }
    }
    return reader.hasFailed ? -1 : count;
}

// Finding a name, and room for a new one

static bool isSameName(const char* a, const char* b) {
    return strlen(a) == strlen(b) && _strncasecmp(a, b, strlen(a)) == 0;
}

// The number after the ~ of a short name, or 0
static uint32_t getTail(const uint8_t* name) {
    uint32_t tail = 0;
    int      i    = 0;

    while (i < 8 && name[i] != '~') {
        i++;
    }
    for (i++; i < 8 && name[i] >= '0' && name[i] <= '9'; i++) {
        tail = tail * 10 + name[i] - '0';
    }
    return tail;
}

// Look for a name in a folder, and for enough free entries in a row to add a new one. Returns false if it can't be read.
bool fatSearchFolder(FATVolume* volume, const DirEntry* folder, const char* name, const uint32_t needed, FATSearch* search) {
    const uint8_t* entry;
    FolderReader   reader;
    EntryParser    parser;
    DirEntry       file;
    bool           isPastEnd = false;

    memset(search, 0, sizeof(*search));
    memset(&parser, 0, sizeof(parser));
    if (openFolder(&reader, volume, folder) == false) {
        return false;
    }

    while ((isPastEnd == false || search->freeCount <= needed) && (entry = nextEntry(&reader)) != NULL) {
        isPastEnd = isPastEnd || entry[0] == FAT_ENTRY_END;

        if (isPastEnd || (volume->isExFAT ? (entry[0] & EXFAT_ENTRY_IN_USE) == 0 : entry[0] == FAT_ENTRY_DELETED)) {
            if (isPastEnd && search->freeCount < needed) {
                search->isEndMoved = true;
            }
            if (search->freeCount <= needed) {
                search->freeAddresses[search->freeCount++] = reader.address;
                search->size                               = reader.size;
            }
        } else if (search->freeCount < needed) {
            search->freeCount = 0;
        }
        if (isPastEnd) {
            continue;
        }

        if (parseEntry(&reader, &parser, entry, &file)) {
            if (volume->isExFAT == false && getTail(entry) > search->highestTail) {
                search->highestTail = getTail(entry);
            }
            if (isSameName(file.name, name) || isSameName(parser.shortName, name)) {
                search->found = true;
                search->entry = file;
                return true;
            }
        }
    }

    if (search->freeCount < needed) {
        search->size = reader.size;
    }
    search->canGrow      = reader.isEnd && reader.cluster != 0 && reader.offset == reader.areaSize && reader.size <= FAT_MAX_FOLDER_SIZE - volume->clusterSize;
    search->firstCluster = folder->start;
    search->lastCluster  = reader.cluster;
    search->isContiguous = reader.isContiguous;
    return reader.hasFailed == false && (isPastEnd || reader.isEnd) && search->highestTail < FAT_MAX_TAIL;
}

// Removing

bool fatIsSameFile(const DirEntry* a, const DirEntry* b) {
    // A folder can have grown
    return strcmp(a->name, b->name) == 0 && a->start == b->start && a->isDirectory == b->isDirectory && (a->isDirectory || a->size == b->size);
}

// Several files can have the same name once it's cut, or without the characters that can't be shown.
static bool findEntrySet(FolderReader* reader, const DirEntry* file, FATEntrySet* set, DirEntry* found) {
    const FATVolume* volume = reader->volume;
    const uint8_t*   entry;
    EntryParser      parser;

    memset(set, 0, sizeof(*set));
    memset(&parser, 0, sizeof(parser));
    while ((entry = nextEntry(reader)) != NULL && entry[0] != FAT_ENTRY_END) {
        const bool isLongName = volume->isExFAT == false && (entry[11] & FAT_ATTR_MASK) == FAT_ATTR_LONG_NAME;

        if (volume->isExFAT ? entry[0] == EXFAT_ENTRY_FILE : isLongName && (entry[0] & FAT_LONG_NAME_LAST)) {
            set->count = 0; // The first one of a file
        }
        if (set->count < FAT_MAX_NAME_SET) {
            set->addresses[set->count] = reader->address;
            set->types[set->count]     = entry[0];
        }
        set->count++;

        if (parseEntry(reader, &parser, entry, found) && fatIsSameFile(found, file)) {
            return set->count <= FAT_MAX_NAME_SET;
        }
        if (volume->isExFAT ? (entry[0] & EXFAT_ENTRY_IN_USE) == 0 : isLongName == false || entry[0] == FAT_ENTRY_DELETED) {
            set->count = 0;
        }
    }
    return false;
}

bool fatFindEntrySet(FATVolume* volume, const DirEntry* folder, const DirEntry* file, FATEntrySet* set) {
    FolderReader reader;
    DirEntry     ignored;

    return openFolder(&reader, volume, folder) && findEntrySet(&reader, file, set, &ignored);
}

// Its entries stay where they are, even if the folder they are in has grown since.
bool fatFindFolderEntrySet(FATVolume* volume, const DirEntry* folder, FATEntrySet* set, DirEntry* current) {
    const DirEntry parent = {.start = folder->parent.start, .size = folder->parent.size, .isContiguous = folder->parent.isContiguous};
    FolderReader   reader;

    return openFolderAsItWas(&reader, volume, &parent) && findEntrySet(&reader, folder, set, current);
}

// The entry that the others depend on goes first: the first one on exFAT, the last one on FAT.
bool fatRemoveEntrySet(FATVolume* volume, const FATEntrySet* set) {
    for (uint32_t i = 0; i < set->count; i++) {
        const uint32_t index = volume->isExFAT ? i : set->count - 1 - i;
        const uint8_t  type  = volume->isExFAT ? set->types[index] & ~EXFAT_ENTRY_IN_USE : FAT_ENTRY_DELETED;

        if (UsbStorageWriteBytes(volume->usbDrive, set->addresses[index], 1, &type) != 0 || (i == 0 && UsbStorageFlush(volume->usbDrive) != 0)) {
            return false;
        }
    }
    return UsbStorageFlush(volume->usbDrive) == 0;
}

bool fatIsEmptyFolder(FATVolume* volume, const DirEntry* folder) {
    const uint8_t* entry;
    FolderReader   reader;
    EntryParser    parser;
    DirEntry       file;

    memset(&parser, 0, sizeof(parser));
    if (openFolder(&reader, volume, folder) == false) {
        return false;
    }
    while ((entry = nextEntry(&reader)) != NULL && entry[0] != FAT_ENTRY_END) {
        if (parseEntry(&reader, &parser, entry, &file)) {
            return false;
        }
    }
    return reader.hasFailed == false;
}

bool fatFindBitmap(FATVolume* volume, uint32_t* firstCluster, uint64_t* size) {
    const uint8_t* entry;
    FolderReader   reader;

    if (openFolder(&reader, volume, &volume->root) == false) {
        return false;
    }
    while ((entry = nextEntry(&reader)) != NULL && entry[0] != FAT_ENTRY_END) {
        const ExFATBitmapEntry* bitmap = (const ExFATBitmapEntry*)entry;

        if (bitmap->type == EXFAT_ENTRY_BITMAP && (bitmap->flags & EXFAT_BITMAP_SECOND) == 0) {
            *firstCluster = bitmap->firstCluster;
            *size         = bitmap->size;
            return true;
        }
    }
    return false;
}

// Making new entries

static char toUpperCase(const char character) {
    return character >= 'a' && character <= 'z' ? character + 'A' - 'a' : character;
}

static bool isShortNameCharacter(const char character) {
    return character > ' ' && character <= '~' && strchr("\"*+,./:;<=>?[\\]|", character) == NULL;
}

// Without a tail, returns false if the name doesn't fit. shortName isn't terminated.
static bool makeShortName(const char* name, const uint32_t tail, uint8_t* shortName) {
    const uint32_t length = strlen(name);
    uint32_t       dot = length, end = 0, baseLength;
    bool           fits         = true;
    char           tailText[12] = "";

    for (uint32_t i = 1; i < length; i++) {
        if (name[i] == '.') {
            dot = i;
        }
    }
    if (tail != 0) {
        sprintf(tailText, "~%u", tail);
    }
    baseLength = 8 - strlen(tailText);

    memset(shortName, ' ', 11);
    for (uint32_t i = 0; i < length; i++) {
        const bool     isExtension = i > dot;
        const uint32_t limit       = isExtension ? 11 : baseLength;

        if (i == dot) {
            end = 8;
            continue;
        }
        if (name[i] == ' ' || name[i] == '.') {
            fits = false;
            continue;
        }
        if (end >= limit) {
            fits = false;
            continue;
        }
        if (isShortNameCharacter(name[i]) == false) {
            fits = false;
        }
        shortName[end++] = isShortNameCharacter(name[i]) ? toUpperCase(name[i]) : '_';
    }
    if (tail != 0) {
        end = 0;
        while (end < baseLength && shortName[end] != ' ') {
            end++;
        }
        memcpy(&shortName[end], tailText, strlen(tailText));
    }
    return fits;
}

static bool hasLowerCase(const char* name) {
    for (; *name != '\0'; name++) {
        if (*name != toUpperCase(*name)) {
            return true;
        }
    }
    return false;
}

uint32_t fatCountEntries(const FATVolume* volume, const char* name) {
    const uint32_t length = strlen(name);
    uint8_t        shortName[11];

    if (length == 0 || length > FAT_WRITE_NAME_MAX || name[0] == ' ' || name[0] == '.' || name[length - 1] == ' ' || name[length - 1] == '.') {
        return 0;
    }
    for (uint32_t i = 0; i < length; i++) {
        if (name[i] < ' ' || name[i] > '~' || strchr("\"*/:<>?\\|", name[i]) != NULL) {
            return 0;
        }
    }

    if (volume->isExFAT) {
        return 2 + (length + EXFAT_NAME_CHARS - 1) / EXFAT_NAME_CHARS;
    }
    if (makeShortName(name, 0, shortName) && hasLowerCase(name) == false) {
        return 1;
    }
    return 1 + (length + FAT_LONG_NAME_CHARS - 1) / FAT_LONG_NAME_CHARS;
}

static void fillFATEntry(const FATVolume* volume, const uint8_t* shortName, const bool isDirectory, const uint32_t cluster, const uint32_t size, FATDirEntry* entry) {
    memset(entry, 0, sizeof(*entry));
    memcpy(entry->name, shortName, sizeof(entry->name));
    entry->attributes       = isDirectory ? FAT_ATTR_DIRECTORY : FAT_ATTR_ARCHIVE;
    entry->creationDate     = FAT_DATE;
    entry->accessDate       = FAT_DATE;
    entry->updateDate       = FAT_DATE;
    entry->firstClusterHigh = volume->entryBits == 32 ? cluster >> 16 : 0;
    entry->firstCluster     = cluster;
    entry->size             = size;
}

static void makeFATEntries(const FATVolume* volume, const char* name, const uint32_t tail, const DirEntry* file, uint8_t* entries, const uint32_t count) {
    const uint32_t length = strlen(name);
    uint8_t        shortName[11];

    if (makeShortName(name, 0, shortName) == false) {
        makeShortName(name, tail, shortName);
    }

    for (uint32_t i = 0; i < count - 1; i++) {
        FATLongNameEntry* entry = (FATLongNameEntry*)&entries[i * FAT_ENTRY_SIZE];
        const uint32_t    order = count - 1 - i;
        uint16_t          characters[FAT_LONG_NAME_CHARS];

        for (int j = 0; j < FAT_LONG_NAME_CHARS; j++) {
            const uint32_t position = (order - 1) * FAT_LONG_NAME_CHARS + j;
            characters[j]           = position < length ? name[position] : position == length ? 0
                                                                                              : 0xFFFF;
        }
        memset(entry, 0, sizeof(*entry));
        entry->order      = order | (i == 0 ? FAT_LONG_NAME_LAST : 0);
        entry->attributes = FAT_ATTR_LONG_NAME;
        entry->checksum   = shortNameChecksum(shortName);
        memcpy(entry->name1, &characters[0], sizeof(entry->name1));
        memcpy(entry->name2, &characters[5], sizeof(entry->name2));
        memcpy(entry->name3, &characters[11], sizeof(entry->name3));
    }
    fillFATEntry(volume, shortName, file->isDirectory, file->start, file->size, (FATDirEntry*)&entries[(count - 1) * FAT_ENTRY_SIZE]);
}

static void setExFATChecksum(uint8_t* entries, const uint32_t count) {
    uint16_t sum = 0;

    for (uint32_t i = 0; i < count; i++) {
        sum = addEntryToSum(sum, &entries[i * FAT_ENTRY_SIZE]);
    }
    ((ExFATFileEntry*)entries)->checksum = sum;
}

static void makeExFATEntries(const char* name, const DirEntry* file, uint8_t* entries, const uint32_t count) {
    ExFATFileEntry*   first  = (ExFATFileEntry*)entries;
    ExFATStreamEntry* stream = (ExFATStreamEntry*)&entries[FAT_ENTRY_SIZE];
    const uint32_t    length = strlen(name);

    memset(entries, 0, count * FAT_ENTRY_SIZE);
    first->type           = EXFAT_ENTRY_FILE;
    first->secondaryCount = count - 1;
    first->attributes     = file->isDirectory ? FAT_ATTR_DIRECTORY : FAT_ATTR_ARCHIVE;
    first->creationTime   = FAT_DATE << 16;
    first->updateTime     = FAT_DATE << 16;
    first->accessTime     = FAT_DATE << 16;

    stream->type          = EXFAT_ENTRY_STREAM;
    stream->flags         = EXFAT_STREAM_ALLOCATED;
    stream->nameLength    = length;
    stream->writtenSize   = file->size;
    stream->firstCluster  = file->start;
    stream->size          = file->size;

    for (uint32_t i = 0; i < length; i++) {
        ExFATNameEntry* entry             = (ExFATNameEntry*)&entries[(2 + i / EXFAT_NAME_CHARS) * FAT_ENTRY_SIZE];

        entry->type                       = EXFAT_ENTRY_NAME;
        entry->name[i % EXFAT_NAME_CHARS] = name[i];
        stream->nameHash                  = addToSum(addToSum(stream->nameHash, toUpperCase(name[i])), 0); // 2 bytes per character
    }
    setExFATChecksum(entries, count);
}

// Changing the entries of a file

// The one that says where the file is. On exFAT, that's the second one and the first one has the checksum of all.
static uint32_t dataEntryIndex(const FATVolume* volume, const uint32_t count) {
    return volume->isExFAT ? 1 : count - 1;
}

static bool readEntrySet(const FATVolume* volume, const FATEntrySet* set, uint8_t* entries) {
    for (uint32_t i = 0; i < set->count; i++) {
        if (UsbStorageReadBytes(volume->usbDrive, set->addresses[i], FAT_ENTRY_SIZE, &entries[i * FAT_ENTRY_SIZE]) != 0) {
            return false;
        }
    }
    return volume->isExFAT == false || set->count > 2;
}

// Only what can have changed: the file never has half of it, as long as both entries are written at once. They aren't if
// they are in two clusters that don't follow each other. That's very rare, and a PC is told to check the drive then.
static bool writeEntrySet(const FATVolume* volume, const FATEntrySet* set, uint8_t* entries) {
    if (volume->isExFAT) {
        uint8_t        sectors[2 * 512];
        const uint32_t offset = set->addresses[0] % 512;
        const uint32_t length = offset + 2 * FAT_ENTRY_SIZE > 512 ? 1024 : 512;

        setExFATChecksum(entries, set->count);
        if (set->addresses[1] == set->addresses[0] + FAT_ENTRY_SIZE) {
            if (UsbStorageReadBytes(volume->usbDrive, set->addresses[0] - offset, length, sectors) != 0) {
                return false;
            }
            memcpy(&sectors[offset], entries, 2 * FAT_ENTRY_SIZE);
            return UsbStorageWriteBytes(volume->usbDrive, set->addresses[0] - offset, length, sectors) == 0 && UsbStorageFlush(volume->usbDrive) == 0;
        }
        return UsbStorageWriteBytes(volume->usbDrive, set->addresses[1], FAT_ENTRY_SIZE, &entries[FAT_ENTRY_SIZE]) == 0 &&
               UsbStorageWriteBytes(volume->usbDrive, set->addresses[0], FAT_ENTRY_SIZE, entries) == 0 && UsbStorageFlush(volume->usbDrive) == 0;
    }
    return UsbStorageWriteBytes(volume->usbDrive, set->addresses[set->count - 1], FAT_ENTRY_SIZE, &entries[(set->count - 1) * FAT_ENTRY_SIZE]) == 0 &&
           UsbStorageFlush(volume->usbDrive) == 0;
}

bool fatSetEntryData(FATVolume* volume, const FATEntrySet* set, const DirEntry* file) {
    uint8_t  entries[FAT_MAX_NAME_SET * FAT_ENTRY_SIZE];
    uint8_t* entry = &entries[dataEntryIndex(volume, set->count) * FAT_ENTRY_SIZE];

    if (readEntrySet(volume, set, entries) == false) {
        return false;
    }
    if (volume->isExFAT) {
        ExFATStreamEntry* stream = (ExFATStreamEntry*)entry;

        stream->flags            = EXFAT_STREAM_ALLOCATED | (file->isContiguous ? EXFAT_STREAM_NO_CHAIN : 0);
        stream->writtenSize      = file->size;
        stream->firstCluster     = file->start;
        stream->size             = file->size;
    } else {
        FATDirEntry* fatEntry = (FATDirEntry*)entry;

        if (volume->entryBits == 32) {
            fatEntry->firstClusterHigh = file->start >> 16;
        }
        fatEntry->firstCluster = file->start;
        fatEntry->size         = file->size;
    }
    return writeEntrySet(volume, set, entries);
}

bool fatSetEntryDate(FATVolume* volume, const FATEntrySet* set, const uint16_t date, const uint16_t time) {
    uint8_t entries[FAT_MAX_NAME_SET * FAT_ENTRY_SIZE];

    if (readEntrySet(volume, set, entries) == false) {
        return false;
    }
    if (volume->isExFAT) {
        ExFATFileEntry* first   = (ExFATFileEntry*)entries;

        first->updateTime       = (uint32_t)(date + FAT_YEAR_2000) << 16 | time;
        first->updateHundredths = 0;
        first->updateOffset     = EXFAT_OFFSET_UTC;
    } else {
        FATDirEntry* fatEntry = (FATDirEntry*)&entries[(set->count - 1) * FAT_ENTRY_SIZE];

        fatEntry->updateDate  = date + FAT_YEAR_2000;
        fatEntry->updateTime  = time;
    }
    return writeEntrySet(volume, set, entries);
}

bool fatCopyEntryData(FATVolume* volume, const FATEntrySet* set, uint8_t* entries, const uint32_t count) {
    uint8_t old[FAT_MAX_NAME_SET * FAT_ENTRY_SIZE];

    if (readEntrySet(volume, set, old) == false) {
        return false;
    }
    if (volume->isExFAT) {
        ExFATFileEntry*   first      = (ExFATFileEntry*)entries;
        ExFATStreamEntry* stream     = (ExFATStreamEntry*)&entries[FAT_ENTRY_SIZE];
        const uint8_t     nameLength = stream->nameLength;
        const uint16_t    nameHash   = stream->nameHash;

        memcpy(entries, old, 2 * FAT_ENTRY_SIZE);
        first->secondaryCount = count - 1;
        stream->nameLength    = nameLength;
        stream->nameHash      = nameHash;
        setExFATChecksum(entries, count);
    } else {
        FATDirEntry* entry = (FATDirEntry*)&entries[(count - 1) * FAT_ENTRY_SIZE];
        FATDirEntry  copy  = *(const FATDirEntry*)&old[(set->count - 1) * FAT_ENTRY_SIZE];

        memcpy(copy.name, entry->name, sizeof(copy.name));
        copy.nameCase = 0; // The long name has it
        *entry        = copy;
    }
    return true;
}

// entries must have room for fatCountEntries() of them.
void fatMakeEntries(const FATVolume* volume, const char* name, const uint32_t tail, const DirEntry* file, uint8_t* entries) {
    if (volume->isExFAT) {
        makeExFATEntries(name, file, entries, fatCountEntries(volume, name));
    } else {
        makeFATEntries(volume, name, tail, file, entries, fatCountEntries(volume, name));
    }
}

// The first two entries of a folder: itself and its parent. exFAT doesn't have them.
void fatMakeDotEntries(const FATVolume* volume, const DirEntry* parent, const uint32_t cluster, uint8_t* entries) {
    const uint32_t parentCluster = parent->start == volume->root.start ? 0 : parent->start;

    fillFATEntry(volume, (const uint8_t*)".          ", true, cluster, 0, (FATDirEntry*)entries);
    fillFATEntry(volume, (const uint8_t*)"..         ", true, parentCluster, 0, (FATDirEntry*)&entries[FAT_ENTRY_SIZE]);
}

// The first entry is written last, the others mean nothing without it.
bool fatStoreEntries(FATVolume* volume, const FATSearch* search, const uint8_t* entries, const uint32_t count) {
    static const uint8_t endEntry[FAT_ENTRY_SIZE];

    // What's after the end of the folder may be old data.
    if (search->isEndMoved && search->freeCount > count && UsbStorageWriteBytes(volume->usbDrive, search->freeAddresses[count], FAT_ENTRY_SIZE, endEntry) != 0) {
        return false;
    }
    for (uint32_t i = count; i-- > 0;) {
        if ((i == 0 && UsbStorageFlush(volume->usbDrive) != 0) ||
            UsbStorageWriteBytes(volume->usbDrive, search->freeAddresses[i], FAT_ENTRY_SIZE, &entries[i * FAT_ENTRY_SIZE]) != 0) {
            return false;
        }
    }
    return UsbStorageFlush(volume->usbDrive) == 0;
}
