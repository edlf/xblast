// SPDX-License-Identifier: GPL-2.0-or-later

#include "xbedump.h"
#include <stdio.h>
#include <string.h>

#define BASE_ADDRESS         0x10000
#define MIN_CERTIFICATE_SIZE 0x1D0

#define ALL_MEDIA   0x800000FF
#define ALL_REGIONS (XBE_REGION_DEBUG | XBE_REGION_ELSEWHERE | XBE_REGION_JAPAN | XBE_REGION_US_CANADA)

static bool isXBEValid; // So far

static void checkValue(const char* label, bool isRight) {
    printf("%-23s%s\n", label, isRight ? "pass" : "fail");
    if (isRight == false) {
        isXBEValid = false;
    }
}

static void printHash(const char* label, const uint8_t hash[20]) {
    printf("\n%s -> ", label);
    for (int i = 0; i < 20; i++) {
        printf("%02x", hash[i]);
    }
}

static void checkSection(XBE_HEADER* header, int number, const Options* options) {
    XBE_SECTION* section = (XBE_SECTION*)getHeaderData(header, header->Sections) + number;
    uint8_t      hash[20];
    bool         isRight;

    hashData(hash, (uint8_t*)header + section->FileAddress, section->FileSize);
    isRight = memcmp(hash, section->ShaHash, sizeof(hash)) == 0;
    printf("Section: %2d Hash:      %s", number, isRight ? "pass" : "fail");
    if (isRight == false) {
        isXBEValid = false;
    }
    if (options->showDetails) {
        printHash("             in File", section->ShaHash);
        printHash("           should be", hash);
    }
    if (options->write) {
        memcpy(section->ShaHash, hash, sizeof(hash));
        printf(" -> corrected");
    }
    printf("\n");
}

static void checkAddresses(XBE_HEADER* header, const Options* options) {
    // The certificate comes right after the header, and the sections after the certificate
    const uint32_t   certificateAddress = BASE_ADDRESS + header->XbeHeaderSize;
    XBE_CERTIFICATE* certificate        = getHeaderData(header, header->Certificate);

    checkValue("Magic XBEH value:", memcmp(header->Magic, "XBEH", sizeof(header->Magic)) == 0);
    checkValue("Image Base Address:", header->BaseAddress == BASE_ADDRESS);
    checkValue("Certificate Address:", header->Certificate == certificateAddress);
    checkValue("Certificate Size  :", certificate->Size >= MIN_CERTIFICATE_SIZE);
    if (options->write && options->key == Key_Habibi) {
        printf("Correcting Mediatypes and Regions  \n");
        certificate->MediaTypes = ALL_MEDIA;
        certificate->GameRegion = ALL_REGIONS;
    }
    checkValue("Section Address:", header->Sections == certificateAddress + certificate->Size);
    checkValue("Debug Address:", header->DebugImportTable == 0);
}

void checkXBE(XBE_HEADER* header, const Options* options) {
    isXBEValid = true;
    checkAddresses(header, options);

    if (options->sign) {
        printf("Patch XOR Keys\n");
        changeAddressKeys(header);
    }
    printf("Kernel Entry:          %08X  (KEY: %08X)\n", header->EntryPoint ^ getEntryPointKey(), getEntryPointKey());
    printf("Kernel Thunk Table:    %08X  (KEY: %08X)\n", header->KernelThunkTable ^ getKernelThunkKey(), getKernelThunkKey());

    for (int i = 0; i < header->NumSections; i++) {
        checkSection(header, i, options);
    }

    // Last, the hashes of the sections are signed too
    if (options->sign) {
        printf("Correcting Signature:\n");
        signHeaders(header);
    }
    checkValue("2048 RSA Signature:", isSignatureValid(header));
    if (options->showDetails) {
        printSignatureDetails(header);
    }

    if (options->write == false) {
        printf("\nXBE file integrity:    %s\n", isXBEValid ? "OK" : "FALSE !!!!!!! FALSE !!!!!");
    }
}
