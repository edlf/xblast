// SPDX-License-Identifier: GPL-2.0-or-later

#include "xbedump.h"
#include "xboxkrnl.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

#define NEW_LINE    "\n                                    : " // Below the other values
#define COUNT_OF(a) (sizeof(a) / sizeof((a)[0]))

#define BYTES_PER_LINE 16

// Keys that the addresses are XORed with
#define RETAIL_ENTRY_KEY 0xA8FC57AB
#define DEBUG_ENTRY_KEY  0x94859D4B
#define RETAIL_THUNK_KEY 0x5B6D40B6
#define DEBUG_THUNK_KEY  0xEFB1F152

typedef struct {
    uint32_t    bit;
    const char* name;
} FlagName;

#define FLAG(name) {name, #name}

static const FlagName initFlags[] = {
    FLAG(XBE_INIT_MOUNT_UTILITY),
    FLAG(XBE_INIT_FORMAT_UTILITY),
    FLAG(XBE_INIT_64M_RAM_ONLY),
    FLAG(XBE_INIT_DONT_SETUP_HDD),
};

static const FlagName mediaTypes[] = {
    FLAG(XBE_MEDIA_HDD),
    FLAG(XBE_MEDIA_XBOX_DVD),
    FLAG(XBE_MEDIA_ANY_CD_OR_DVD),
    FLAG(XBE_MEDIA_CD),
    FLAG(XBE_MEDIA_1LAYER_DVDROM),
    FLAG(XBE_MEDIA_2LAYER_DVDROM),
    FLAG(XBE_MEDIA_1LAYER_DVDR),
    FLAG(XBE_MEDIA_2LAYER_DVDR),
    FLAG(XBE_MEDIA_USB),
    FLAG(XBE_MEDIA_ALLOW_UNLOCKED_HDD),
};

static const FlagName gameRegions[] = {
    FLAG(XBE_REGION_US_CANADA),
    FLAG(XBE_REGION_JAPAN),
    FLAG(XBE_REGION_ELSEWHERE),
    FLAG(XBE_REGION_DEBUG),
};

static const FlagName sectionFlags[] = {
    FLAG(XBE_SEC_WRITABLE),
    FLAG(XBE_SEC_PRELOAD),
    FLAG(XBE_SEC_EXECUTABLE),
    FLAG(XBE_SEC_INSERTED_FILE),
    FLAG(XBE_SEC_RO_HEAD_PAGE),
    FLAG(XBE_SEC_RO_TAIL_PAGE),
};

// Values

static void printValue(const char* label, uint32_t value) {
    printf("%-36s: 0x%08X\n", label, value);
}

static void printDate(const char* label, uint32_t value) {
    const time_t date = value;

    printf("%-36s: 0x%08X %s", label, value, ctime(&date)); // Ends with a new line
}

static void printFlags(const char* label, uint32_t value, const FlagName* names, int count) {
    printf("%-36s: ", label);
    if (value == 0) {
        printf(NEW_LINE "none\n");
        return;
    }
    printf("0x%08X", value);
    for (int i = 0; i < count; i++) {
        if (value & names[i].bit) {
            printf(NEW_LINE "%s ", names[i].name);
        }
    }
    printf("\n");
}

// The last two are how it is with the keys that are normally used
static void printEncryptedAddress(const char* label, uint32_t value, uint32_t key, uint32_t retailKey, uint32_t debugKey) {
    printf("%-36s: 0x%08X ", label, value);
    printf(NEW_LINE "0x%08X  (Actual)", value ^ key);
    printf(NEW_LINE "0x%08X  (Retail)", value ^ retailKey);
    printf(NEW_LINE "0x%08X  (Debug)\n", value ^ debugKey);
}

// Only the characters that are also in ASCII are right
static void printUnicode(const int16_t* text) {
    for (; *text != 0; text++) {
        printf("%c", *text);
    }
}

static void printBytes(const uint8_t* bytes, int count) {
    for (int i = 0; i < count; i++) {
        printf("%02X ", bytes[i]);
    }
    printf("\n");
}

static void printByteLines(const uint8_t* bytes, int count) {
    for (int i = 0; i < count; i++) {
        if (i % BYTES_PER_LINE == 0) {
            printf("\n                                      ");
        }
        printf("%02x ", bytes[i]);
    }
    printf("\n");
}

static void printHash(const uint8_t hash[20]) {
    for (int i = 0; i < 20; i++) {
        printf("%02X", hash[i]);
    }
}

// The keys, for a configuration file

static void printKey(const uint8_t key[16]) {
    for (int i = 0; i < 16; i++) {
        printf("%02x", key[i]);
    }
    printf("\n");
}

void showXbgs(XBE_HEADER* header) {
    const XBE_CERTIFICATE* certificate = getHeaderData(header, header->Certificate);

    printf("#\n# ");
    printUnicode(certificate->TitleName);
    printf("\n#\n[Game-%08X]\n\n\tNAME=", certificate->TitleId);
    printUnicode(certificate->TitleName);
    printf("\n\n\tID=%08X\n\n", certificate->TitleId);
    printf("\tHASH_METHOD=HM_UNKNOWN\n\n");
    printf("\tWHICH_KEY=KEY_SIG\n\n");
    printf("\tKEY_SIG=");
    printKey(certificate->SignatureKey);
    printf("\tKEY_LAN=");
    printKey(certificate->LanKey);
    printf("\n");
    for (size_t i = 0; i < COUNT_OF(certificate->AlternateSignatureKeys); i++) {
        printf("\tKEY_ALT%zu=", i + 1);
        printKey(certificate->AlternateSignatureKeys[i]);
    }
    printf("\n");
}

// Header

// NULL if this address isn't in the XBE
static const uint32_t* findImport(XBE_HEADER* header, uint32_t address) {
    const XBE_SECTION* sections = getHeaderData(header, header->Sections);

    for (int i = 0; i < header->NumSections; i++) {
        const uint32_t offset = address - sections[i].VirtualAddress;

        if (address >= sections[i].VirtualAddress && offset < sections[i].VirtualSize) {
            return (const uint32_t*)((const uint8_t*)header + sections[i].FileAddress + offset);
        }
    }
    printf("Couldn't find 0x%X\n", address);
    return NULL;
}

// The list ends with a 0
static void showKernelImports(XBE_HEADER* header) {
    uint32_t address = header->KernelThunkTable ^ getKernelThunkKey();

    while (true) {
        const uint32_t* import = findImport(header, address);
        uint32_t        number;

        if (import == NULL) {
            printf("Kernel thunk table broken!\n");
            return;
        }
        if (*import == 0) {
            return;
        }

        number = *import & 0x7FFFFFFF;
        printf("%-36s: 0x%08X (@%u", "Kernel import", *import, number);
        if (number < COUNT_OF(xboxkrnlExports) && xboxkrnlExports[number] != NULL) {
            printf(", %s", xboxkrnlExports[number]);
        }
        printf(")\n");
        address += sizeof(uint32_t);
    }
}

static void showHeader(XBE_HEADER* header) {
    printf("\nXBE header\n~~~~~~~~~~\n");
    printf("%-36s: %.4s\n", "Magic", (const char*)header->Magic);
    printf("%-36s: %s", "RSA digital signature", isSignatureValid(header) ? "(Valid)" : "(Fail)");
    printByteLines(header->HeaderSignature, sizeof(header->HeaderSignature));
    printValue("Base address", header->BaseAddress);
    printValue("Size of all headers:", header->HeaderSize);
    printValue("Size of entire image", header->ImageSize);
    printValue("Size of this header", header->XbeHeaderSize);
    printDate("Image timestamp", header->Timestamp);
    printValue("Pointer to certificate data", header->Certificate);
    printValue("Number of sections", header->NumSections);
    printValue("Pointer to section headers", header->Sections);
    printFlags("Initialization flags", header->InitFlags, initFlags, COUNT_OF(initFlags));
    printEncryptedAddress("Entrypoint", header->EntryPoint, getEntryPointKey(), RETAIL_ENTRY_KEY, DEBUG_ENTRY_KEY);
    printValue("Pointer to TLS directory", header->TlsDirectory);
    printValue("Stack commit size", header->StackCommit);
    printValue("Heap reserve size", header->HeapReserve);
    printValue("Heap commit size", header->HeapCommit);
    printValue("PE base address", header->PeBaseAddress);
    printValue("PE image size", header->PeImageSize);
    printValue("PE checksum", header->PeChecksum);
    printDate("PE timestamp", header->PeTimestamp);
    printf("%-36s: 0x%08X (\"%s\")\n", "PC path and filename to EXE", header->PcExePath, (const char*)getHeaderData(header, header->PcExePath));
    printf("%-36s: 0x%08X (\"%s\")\n", "PC filename to EXE", header->PcExeFilename, (const char*)getHeaderData(header, header->PcExeFilename));
    printf("%-36s: 0x%08X (\"", "PC filename to EXE (Unicode)", header->PcExeFilenameUnicode);
    printUnicode(getHeaderData(header, header->PcExeFilenameUnicode));
    printf("\")\n");
    printEncryptedAddress("Pointer to kernel thunk table", header->KernelThunkTable, getKernelThunkKey(), RETAIL_THUNK_KEY, DEBUG_THUNK_KEY);
    showKernelImports(header);
    printValue("Non-kernel import table (debug only)", header->DebugImportTable);
    printValue("Number of library headers", header->NumLibraries);
    printValue("Pointer to library headers", header->Libraries);
    printValue("Pointer to kernel library header", header->KernelLibrary);
    printValue("Pointer to XAPI library header", header->XapiLibrary);
    printValue("Pointer to logo bitmap", header->LogoBitmap);
    printValue("Size of logo bitmap", header->LogoBitmapSize);
}

// Certificate

// The list ends with a 0 if it isn't full
static void showAlternateTitleIds(const uint32_t ids[16]) {
    printf("%-36s: ", "Alternate title ID's");
    if (ids[0] == 0) {
        printf("\n\tnone\n");
        return;
    }
    for (int i = 0; i < 16 && ids[i] != 0; i++) {
        if (i % 8 == 0) {
            printf("\n\t");
        }
        printf("0x%x ", ids[i]);
    }
    printf("\n");
}

static void showCertificate(const XBE_CERTIFICATE* certificate) {
    printf("\nCertificate\n~~~~~~~~~~~\n");
    printValue("Size of certificate", certificate->Size);
    printDate("Certificate timestamp", certificate->Timestamp);
    printValue("Title ID", certificate->TitleId);
    printf("%-36s: \"", "Title name");
    printUnicode(certificate->TitleName);
    printf("\"\n");
    showAlternateTitleIds(certificate->AlternateTitleIds);
    printFlags("Allowed media types", certificate->MediaTypes, mediaTypes, COUNT_OF(mediaTypes));
    printFlags("Allowed game regions", certificate->GameRegion, gameRegions, COUNT_OF(gameRegions));
    printValue("Allowed game rating", certificate->GameRating);
    printValue("Disk number", certificate->DiskNumber);
    printValue("Version", certificate->Version);
    printf("%-36s: ", "LAN key");
    printBytes(certificate->LanKey, sizeof(certificate->LanKey));
    printf("%-36s: ", "Signature key");
    printBytes(certificate->SignatureKey, sizeof(certificate->SignatureKey));
    printf("%-36s: ", "Alternate signature keys");
    printByteLines(certificate->AlternateSignatureKeys[0], sizeof(certificate->AlternateSignatureKeys));
}

// Sections and libraries

static void showSection(XBE_HEADER* header, int number) {
    const XBE_SECTION* section = (const XBE_SECTION*)getHeaderData(header, header->Sections) + number;
    uint8_t            hash[20];

    printf("\nSection Header %i\n~~~~~~~~~~~~~~~~~\n", number);
    printFlags("Flags", section->Flags, sectionFlags, COUNT_OF(sectionFlags));
    printf("%-36s: 0x%08X \n", "Flags", section->Flags);
    printValue("Virtual address", section->VirtualAddress);
    printValue("Virtual size", section->VirtualSize);
    printValue("File address", section->FileAddress);
    printValue("File size", section->FileSize);
    printf("%-36s: 0x%08X (\"%s\")\n", "Section name Address", section->SectionName, (const char*)getHeaderData(header, section->SectionName));
    printValue("Section reference count", section->SectionReferenceCount);
    printValue("Head shared page reference count", section->HeadReferenceCount);
    printValue("Tail shared page reference count", section->TailReferenceCount);

    hashData(hash, (const uint8_t*)header + section->FileAddress, section->FileSize);
    printf("%-36s: ", "SHA1 hash");
    printHash(section->ShaHash);
    if (memcmp(hash, section->ShaHash, sizeof(hash)) == 0) {
        printf("  (Valid)\n");
    } else {
        printf("   (False)\n%-36s: ", "SHA1 hash (Needed)");
        printHash(hash);
        printf("\n");
    }
}

static void showLibrary(XBE_HEADER* header, int number) {
    const XBE_LIBRARY* library = (const XBE_LIBRARY*)getHeaderData(header, header->Libraries) + number;

    printf("\nLibrary %i\n~~~~~~~~~~\n", number);
    printf("%-36s: \"%.8s\"\n", "Library name", (const char*)library->Name);
    printValue("Major Version", library->MajorVersion);
    printValue("Middle Version", library->MiddleVersion);
    printValue("Minor Version", library->MinorVersion);
    printValue("Flags", library->Flags);
}

void showXBE(XBE_HEADER* header, const Options* options) {
    if (options->showHeader) {
        showHeader(header);
    }
    if (options->showCertificate) {
        showCertificate(getHeaderData(header, header->Certificate));
    }
    if (options->showSections) {
        for (int i = 0; i < header->NumSections; i++) {
            showSection(header, i);
        }
    }
    if (options->showLibraries) {
        for (int i = 0; i < header->NumLibraries; i++) {
            showLibrary(header, i);
        }
    }
}
