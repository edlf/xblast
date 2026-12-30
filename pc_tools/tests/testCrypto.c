// SPDX-License-Identifier: GPL-2.0-or-later

#include "BootEEPROM.h"
#include "BootHddKey.h"
#include "crc32.h"
#include "fakes.h"
#include "md5.h"
#include "rc4.h"
#include "sha1.h"
#include "string.h"
#include "tests.h"

// Results published with the algorithms, not made with this code
static void testKnownResults(void) {
    static const uint8_t sha1Result[]     = {0xA9, 0x99, 0x3E, 0x36, 0x47, 0x06, 0x81, 0x6A, 0xBA, 0x3E,
                                             0x25, 0x71, 0x78, 0x50, 0xC2, 0x6C, 0x9C, 0xD0, 0xD8, 0x9D};
    static const uint8_t sha1LongResult[] = {0x84, 0x98, 0x3E, 0x44, 0x1C, 0x3B, 0xD2, 0x6E, 0xBA, 0xAE,
                                             0x4A, 0xA1, 0xF9, 0x51, 0x29, 0xE5, 0xE5, 0x46, 0x70, 0xF1};
    static const uint8_t hmacResult[]     = {0xEF, 0xFC, 0xDF, 0x6A, 0xE5, 0xEB, 0x2F, 0xA2, 0xD2, 0x74, 0x16, 0xD5, 0xF1, 0x84, 0xDF, 0x9C, 0x25, 0x9A, 0x7C, 0x79};
    static const uint8_t md5Result[]      = {0x90, 0x01, 0x50, 0x98, 0x3C, 0xD2, 0x4F, 0xB0,
                                             0xD6, 0x96, 0x3F, 0x7D, 0x28, 0xE1, 0x7F, 0x72};
    static const uint8_t rc4Result[]      = {0xBB, 0xF3, 0x16, 0xE8, 0xD9, 0x40, 0xAF, 0x0A, 0xD3};
    SHA1Context          sha1;
    MD5_CTX              md5;
    uint8_t              digest[20];
    RC4Context           rc4;
    uint8_t              text[] = "Plaintext";

    startTest("SHA-1, HMAC, MD5, RC4 and CRC32: known results");
    SHA1Reset(&sha1);
    SHA1Input(&sha1, (const uint8_t*)"abc", 3);
    SHA1Result(&sha1, digest);
    CHECK(memcmp(digest, sha1Result, sizeof(digest)) == 0);

    SHA1Reset(&sha1); // The size doesn't fit behind this text anymore, and needs a block of its own
    SHA1Input(&sha1, (const uint8_t*)"abcdbcdecdefdefgefghfghighijhijk", 32);
    SHA1Input(&sha1, (const uint8_t*)"ijkljklmklmnlmnomnopnopq", 24);
    SHA1Result(&sha1, digest);
    CHECK(memcmp(digest, sha1LongResult, sizeof(digest)) == 0);

    hashWithKey((const uint8_t*)"Jefe", 4, (const uint8_t*)"what do ya want ", 16, (const uint8_t*)"for nothing?", 12, digest);
    CHECK(memcmp(digest, hmacResult, sizeof(digest)) == 0);

    MD5_Init(&md5);
    MD5_Update(&md5, "abc", 3);
    MD5_Final(digest, &md5);
    CHECK(memcmp(digest, md5Result, sizeof(md5Result)) == 0);

    RC4Init(&rc4, (const uint8_t*)"Key", 3);
    RC4Crypt(&rc4, text, 9);
    CHECK(memcmp(text, rc4Result, sizeof(rc4Result)) == 0);

    CHECK(~crc32buf((const uint8_t*)"123456789", 9) == 0xCBF43926);
    CHECK(crc32buf(NULL, 0) == 0xFFFFFFFF);
}

static void testEepromEncryption(void) {
    static const struct {
        XboxMotherboardRevision revision;
        EEPROM_EncryptVersion   version;
    } consoles[] = {
        {XboxMotherboardRevision_1_0, EEPROM_EncryptV1_0},
        {XboxMotherboardRevision_1_1, EEPROM_EncryptV1_1},
        {XboxMotherboardRevision_1_4, EEPROM_EncryptV1_1},
        {XboxMotherboardRevision_1_6, EEPROM_EncryptV1_6},
    };
    EEPROMDATA      copy;
    DecryptedEEPROM decrypted;

    startTest("EEPROM encryption of each console version");
    resetXbox(NO_MODCHIP, false);
    for (int i = 0; i < sizeof(consoles) / sizeof(consoles[0]); i++) {
        xbox.revision = consoles[i].revision;
        memcpy(&copy, getRecoveryImage(), sizeof(copy));

        CHECK(EepromSanityCheck(&copy) == consoles[i].version);
        CHECK(decryptEEPROMData(&copy, &decrypted) == consoles[i].version);
        encryptEEPROMData(&decrypted, &copy, consoles[i].version);
        CHECK(memcmp(&copy, getRecoveryImage(), sizeof(copy)) == 0);

        copy.HDDKkey[3] ^= 1;
        CHECK(EepromSanityCheck(&copy) == EEPROM_EncryptInvalid);
    }
}

void testCrypto(void) {
    testKnownResults();
    testEepromEncryption();
}
