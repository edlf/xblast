// SPDX-License-Identifier: GPL-2.0-or-later

#include "BootHddKey.h"
#include "BootEEPROM.h"
#include "lib/cromwell/cromString.h"
#include "sha1.h"
#include "string.h"
#include <stdarg.h>

int copy_swap_trim(uint8_t* dst, uint8_t* src, int len) {
    uint8_t tmp;
    int     i;
    for (i = 0; i < len; i += 2) {
        tmp        = src[i]; // allow swap in place
        dst[i]     = src[i + 1];
        dst[i + 1] = tmp;
    }

    --dst;
    for (i = len; i > 0; --i) {
        if (dst[i] != ' ') {
            dst[i + 1] = 0;
            break;
        }
    }
    return i;
}

static void HMAC1hddReset(int version, SHA1Context* context) {
    SHA1Reset(context);
    switch (version) {
    case 9:
        context->hash[0] = 0x85F9E51A;
        context->hash[1] = 0xE04613D2;
        context->hash[2] = 0x6D86A50C;
        context->hash[3] = 0x77C32E3C;
        context->hash[4] = 0x4BD717A4;
        break;
    case 10:
        context->hash[0] = 0x72127625;
        context->hash[1] = 0x336472B9;
        context->hash[2] = 0xBE609BEA;
        context->hash[3] = 0xF55E226B;
        context->hash[4] = 0x99958DAC;
        break;
    case 11:
        context->hash[0] = 0x39B06E79;
        context->hash[1] = 0xC9BD25E8;
        context->hash[2] = 0xDBC6B498;
        context->hash[3] = 0x40B4389D;
        context->hash[4] = 0x86BBD7ED;
        break;
    case 12:
        context->hash[0] = 0x8058763a;
        context->hash[1] = 0xf97d4e0e;
        context->hash[2] = 0x865a9762;
        context->hash[3] = 0x8a3d920d;
        context->hash[4] = 0x08995b2c;
        break;
    }
    context->size = SHA1BlockSize; // The block with the key is already part of these values
}

static void HMAC2hddReset(int version, SHA1Context* context) {
    SHA1Reset(context);
    switch (version) {
    case 9:
        context->hash[0] = 0x5D7A9C6B;
        context->hash[1] = 0xE1922BEB;
        context->hash[2] = 0xB82CCDBC;
        context->hash[3] = 0x3137AB34;
        context->hash[4] = 0x486B52B3;
        break;
    case 10:
        context->hash[0] = 0x76441D41;
        context->hash[1] = 0x4DE82659;
        context->hash[2] = 0x2E8EF85E;
        context->hash[3] = 0xB256FACA;
        context->hash[4] = 0xC4FE2DE8;
        break;
    case 11:
        context->hash[0] = 0x9B49BED3;
        context->hash[1] = 0x84B430FC;
        context->hash[2] = 0x6B8749CD;
        context->hash[3] = 0xEBFE5FE5;
        context->hash[4] = 0xD96E7393;
        break;
    case 12:
        context->hash[0] = 0x01075307;
        context->hash[1] = 0xa2f1e037;
        context->hash[2] = 0x1186eeea;
        context->hash[3] = 0x88da9992;
        context->hash[4] = 0x168a5609;
        break;
    }
    context->size = SHA1BlockSize; // The block with the key is already part of these values
}

void HMAC_SHA1(uint8_t* result,
               uint8_t* key, int key_length,
               uint8_t* text1, int text1_length,
               uint8_t* text2, int text2_length) {
    uint8_t            state1[0x40];
    uint8_t            state2[0x40 + 0x14];
    int                i;
    struct SHA1Context context;

    for (i = 0x40 - 1; i >= key_length; --i) {
        state1[i] = 0x36;
    }
    for (; i >= 0; --i) {
        state1[i] = key[i] ^ 0x36;
    }

    SHA1Reset(&context);
    SHA1Input(&context, state1, 0x40);
    SHA1Input(&context, text1, text1_length);
    SHA1Input(&context, text2, text2_length);
    SHA1Result(&context, &state2[0x40]);

    for (i = 0x40 - 1; i >= key_length; --i) {
        state2[i] = 0x5C;
    }
    for (; i >= 0; --i) {
        state2[i] = key[i] ^ 0x5C;
    }

    SHA1Reset(&context);
    SHA1Input(&context, state2, 0x40 + 0x14);
    SHA1Result(&context, result);
}


void HMAC_hdd_calculation(int version, uint8_t* HMAC_result, ...) {
    va_list            args;
    struct SHA1Context context;
    uint8_t            firstHash[SHA1HashSize];

    va_start(args, HMAC_result);

    HMAC1hddReset(version, &context);
    while (1) {
        uint8_t* buffer = va_arg(args, uint8_t*);
        int      length;

        if (buffer == NULL) {
            break;
        }
        length = va_arg(args, int);
        SHA1Input(&context, buffer, length);
    }
    va_end(args);

    SHA1Result(&context, firstHash);
    HMAC2hddReset(version, &context);
    SHA1Input(&context, firstHash, sizeof(firstHash));
    SHA1Result(&context, HMAC_result);
}


uint32_t BootHddKeyGenerateEepromKeyData(
    uint8_t* pbEeprom_data,
    uint8_t* pbResult

) {

    uint8_t baEepromDataLocalCopy[0x30];
    int     version = 0;

    version         = decryptEEPROMData(pbEeprom_data, baEepromDataLocalCopy);

    // copy out HDKey
    memcpy(pbResult, &baEepromDataLocalCopy[28], 16);

    return version;
}
