// SPDX-License-Identifier: GPL-2.0-or-later

// Puts XBlast OS, compressed with LZMA, in the image for the flash and in the XBE.

#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../include/BiosIdentifier.h"
#include "../../include/config.h"
#include "../xbedump/xbestructure.h"
#include "crc32.h"
#include "gitHash.h"
#include "md5.h"
#include "sha1.h"

#define KB 1024

// The image for the flash:
//   0                       Boot loader
//   BL_END_ADDR             HashedSize of the OS, then the OS
//   ROM_SIZE - ROM_RESERVED Free, for the settings
//   ROM_CRC                 CRC32 of everything before the settings
//   At the very end         BiosIdentifier
#define ROM_SIZE            (256 * KB)
#define ROM_RESERVED        (4 * KB)
#define ROM_OS_START        (BL_END_ADDR + sizeof(HashedSize))
#define ROM_CRC             0x3FDFC
#define ROM_MAX_OS_SIZE     (ROM_SIZE - ROM_RESERVED - ROM_OS_START)
#define LOADER_START_OFFSET 0x40 // _start_checksum in 2bBootStartup.S

// The XBE: headers, then its only section. That one has the code of xbeboot.S, and the OS.
#define XBE_OS_SIZE_OFFSET 0x1084 // compressedOSSize in xbeboot.S
#define XBE_OS_START       0x3000 // compressedOSStart in xbeboot.S
#define XBE_MAX_OS_SIZE    (1024 * KB)
#define XBE_PADDING        32

// The boot loader checks these before it runs the code or the OS
typedef struct {
    uint8_t  hash[SHA1HashSize];
    uint32_t size;
} HashedSize;

static void fail(const char* format, ...) {
    va_list arguments;

    va_start(arguments, format);
    vfprintf(stderr, format, arguments);
    va_end(arguments);
    fprintf(stderr, "\nAborting\n");
    exit(EXIT_FAILURE);
}

// The buffer has maxSize bytes, with zeros after the file
static uint8_t* readFile(const char* name, uint32_t maxSize, uint32_t* size) {
    uint8_t* buffer = calloc(1, maxSize);
    FILE*    file   = fopen(name, "rb");

    if (buffer == NULL) {
        fail("Not enough memory");
    }
    if (file == NULL) {
        fail("Unable to open %s : %s", name, strerror(errno));
    }
    *size = fread(buffer, 1, maxSize, file);
    if (ferror(file)) {
        fail("Unable to read %s : %s", name, strerror(errno));
    }
    if (fgetc(file) != EOF) {
        fail("%s is too big. Maximum size allowed: %u bytes", name, maxSize);
    }
    fclose(file);
    return buffer;
}

static void writeFile(const char* name, const uint8_t* data, uint32_t size) {
    FILE* file = fopen(name, "wb");

    if (file == NULL) {
        fail("Unable to open %s : %s", name, strerror(errno));
    }
    if (fwrite(data, 1, size, file) != size || fclose(file) != 0) {
        fail("Unable to write %s : %s", name, strerror(errno));
    }
    printf("File created             : %s\n\n", name);
}

static void printHash(const uint8_t* hash, int size) {
    for (int i = 0; i < size; i++) {
        printf("%02X", hash[i]);
    }
    printf("\n");
}

// The size is already there. It includes the HashedSize itself.
static void addLoaderHash(uint8_t* rom) {
    HashedSize  loader;
    SHA1Context context;
    uint32_t    start;

    memcpy(&start, &rom[LOADER_START_OFFSET], sizeof(start));
    memset(&rom[LOADER_START_OFFSET], 0, sizeof(start)); // Only needed here
    if (start > BL_END_ADDR - sizeof(loader)) {
        fail("The boot loader has a wrong start address: 0x%X", start);
    }

    memcpy(&loader, &rom[start], sizeof(loader));
    if (loader.size < sizeof(loader) || loader.size > BL_END_ADDR - start) {
        fail("The boot loader doesn't fit. Total size required: %u bytes, maximum size allowed: %u bytes", start + loader.size, BL_END_ADDR);
    }

    SHA1Reset(&context);
    SHA1Input(&context, &rom[start + sizeof(loader)], loader.size - sizeof(loader));
    SHA1Result(&context, loader.hash);
    memcpy(&rom[start], &loader, sizeof(loader));

    printf("Boot loader start        : 0x%X\n", start);
    printf("Boot loader size         : %u bytes\n", loader.size);
}

static void addOS(uint8_t* rom, const uint8_t* os, uint32_t size) {
    HashedSize  header = {.size = size};
    SHA1Context context;

    SHA1Reset(&context);
    SHA1Input(&context, os, size);
    SHA1Result(&context, header.hash);

    memcpy(&rom[BL_END_ADDR], &header, sizeof(header));
    memcpy(&rom[ROM_OS_START], os, size);
    memset(&rom[ROM_OS_START + size], 0xFF, ROM_SIZE - ROM_OS_START - size); // Like erased flash

    printf("Compressed OS start      : 0x%zX\n", ROM_OS_START);
    printf("Compressed OS size       : %u bytes\n", size);
    printf("Maximum size             : %zu bytes, %.2f%% used\n", ROM_MAX_OS_SIZE, 100.0 * size / ROM_MAX_OS_SIZE);
}

// XBlast OS finds its settings with this one, and only accepts updates that have it
static void addBiosIdentifier(uint8_t* rom, uint32_t biosSize) {
    struct BiosIdentifier* id = (struct BiosIdentifier*)&rom[ROM_SIZE - sizeof(struct BiosIdentifier)];
    MD5_CTX                context;

    memset(id, 0, sizeof(*id));
    memcpy(id->Magic, "AUTO", sizeof(id->Magic));
    id->HeaderVersion = CurrentHeaderVersion;
    id->XboxVersion   = BiosID_Version10 | BiosID_Version11 | BiosID_Version12 | BiosID_Version13 |
                      BiosID_Version14 | BiosID_Version15 | BiosID_Version16 | BiosID_Version17;
    id->VideoEncoder = BiosID_VideoEncoder_Conexant | BiosID_VideoEncoder_Focus | BiosID_VideoEncoder_Xcalibur;
    id->Option1      = Option1_SaveSettingsLocationBit;
    id->BiosSize     = biosSize;
    snprintf(id->Name, sizeof(id->Name), "%s %s", PROG_NAME, VERSION GIT_HASH);

    MD5_Init(&context);
    MD5_Update(&context, rom, biosSize);
    MD5_Final(id->MD5Hash, &context);

    printf("Name                     : %s\n", id->Name);
    printf("BIOS size                : %u bytes\n", id->BiosSize);
    printf("MD5 hash                 : ");
    printHash(id->MD5Hash, sizeof(id->MD5Hash));
}

static void addCRC(uint8_t* rom) {
    const uint32_t crc = crc32buf(rom, ROM_SIZE - ROM_RESERVED);

    memcpy(&rom[ROM_CRC], &crc, sizeof(crc));
    printf("CRC32                    : 0x%08X\n", crc);
}

static void makeROM(const char* loaderName, const char* osName, const char* romName) {
    uint32_t loaderSize, osSize;
    uint8_t* rom = readFile(loaderName, ROM_SIZE, &loaderSize);
    uint8_t* os  = readFile(osName, ROM_MAX_OS_SIZE, &osSize);

    printf("ROM Mode\n");
    addLoaderHash(rom);
    addOS(rom, os, osSize);
    addBiosIdentifier(rom, ROM_OS_START + osSize);
    addCRC(rom);
    writeFile(romName, rom, ROM_SIZE);

    free(os);
    free(rom);
}

// The kernel of the Xbox checks it. The size of the section is hashed too.
static void hashSection(XBE_SECTION* section, const uint8_t* xbe) {
    SHA1Context context;

    SHA1Reset(&context);
    SHA1Input(&context, (const uint8_t*)&section->FileSize, sizeof(section->FileSize));
    SHA1Input(&context, &xbe[section->FileAddress], section->FileSize);
    SHA1Result(&context, section->ShaHash);
}

static void makeXBE(const char* xbeName, const char* osName) {
    uint32_t     loaderSize, osSize, xbeSize;
    uint8_t*     xbe     = readFile(xbeName, XBE_OS_START + XBE_MAX_OS_SIZE + XBE_PADDING, &loaderSize);
    uint8_t*     os      = readFile(osName, XBE_MAX_OS_SIZE, &osSize);
    XBE_HEADER*  header  = (XBE_HEADER*)xbe;
    XBE_SECTION* section = (XBE_SECTION*)&xbe[header->Sections - header->BaseAddress];

    printf("XBE Mode\n");

    memcpy(&xbe[XBE_OS_START], os, osSize);
    memcpy(&xbe[XBE_OS_SIZE_OFFSET], &osSize, sizeof(osSize));
    xbeSize              = XBE_OS_START + osSize / 16 * 16 + XBE_PADDING;

    header->ImageSize    = xbeSize;
    section->FileSize    = xbeSize - section->FileAddress;
    section->VirtualSize = section->FileSize;
    hashSection(section, xbe);

    printf("Size of all headers      : 0x%08X\n", header->HeaderSize);
    printf("Size of entire image     : 0x%08X\n", header->ImageSize);
    printf("Virtual address          : 0x%08X\n", section->VirtualAddress);
    printf("Virtual size             : 0x%08X\n", section->VirtualSize);
    printf("File address             : 0x%08X\n", section->FileAddress);
    printf("File size                : 0x%08X\n", section->FileSize);
    printf("Section hash             : ");
    printHash(section->ShaHash, sizeof(section->ShaHash));
    writeFile(xbeName, xbe, xbeSize);

    free(os);
    free(xbe);
}

static void showUsage(const char* progname) {
    printf("Usage:\n");
    printf("%s -xbe xbename romname\n", progname);
    printf("\tGenerates Xbox .xbe executable xbename from the rom image romname\n\n");

    printf("%s -rom blname romname image256name\n", progname);
    printf("\tGenerates the 256KB Xbox bios image image256name, from the\n");
    printf("\tbootloader image blname, and the rom image romname\n\n");
}

int main(int argc, const char* argv[]) {
    printf("ImageBLD Hasher by XBL Project (c) hamtitampti\n");

    if (argc == 4 && strcmp(argv[1], "-xbe") == 0) {
        makeXBE(argv[2], argv[3]);
    } else if (argc == 5 && strcmp(argv[1], "-rom") == 0) {
        makeROM(argv[2], argv[3], argv[4]);
    } else {
        showUsage(argv[0]);
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
