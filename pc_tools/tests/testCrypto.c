#include "BootEEPROM.h"
#include "fakes.h"
#include "rc4.h"
#include "sha1.h"
#include "string.h"
#include "tests.h"

// Results published with the algorithms, not made with this code
static void testKnownResults(void) {
    static const uint8_t sha1Result[] = {0xA9, 0x99, 0x3E, 0x36, 0x47, 0x06, 0x81, 0x6A, 0xBA, 0x3E,
                                         0x25, 0x71, 0x78, 0x50, 0xC2, 0x6C, 0x9C, 0xD0, 0xD8, 0x9D};
    static const uint8_t rc4Result[]  = {0xBB, 0xF3, 0x16, 0xE8, 0xD9, 0x40, 0xAF, 0x0A, 0xD3};
    SHA1Context          sha1;
    uint8_t              digest[20];
    rc4_key              key;
    unsigned char        text[] = "Plaintext";

    startTest("SHA-1 and RC4: known results");
    SHA1Reset(&sha1);
    SHA1Input(&sha1, (const uint8_t *)"abc", 3);
    SHA1Result(&sha1, digest);
    CHECK(memcmp(digest, sha1Result, sizeof(digest)) == 0);

    rc4_prepare_key((unsigned char *)"Key", 3, &key);
    rc4_crypt(text, 9, &key);
    CHECK(memcmp(text, rc4Result, sizeof(rc4Result)) == 0);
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
    EEPROMDATA    copy;
    unsigned char decrypted[0x30];

    startTest("EEPROM encryption of each console version");
    resetXbox(NO_MODCHIP, false);
    for (int i = 0; i < sizeof(consoles) / sizeof(consoles[0]); i++) {
        xbox.revision = consoles[i].revision;
        memcpy(&copy, getRecoveryImage(), sizeof(copy));

        CHECK(EepromSanityCheck(&copy) == consoles[i].version);
        CHECK(decryptEEPROMData((unsigned char *)&copy, decrypted) == consoles[i].version);
        encryptEEPROMData(decrypted, &copy, consoles[i].version);
        CHECK(memcmp(&copy, getRecoveryImage(), sizeof(copy)) == 0);

        copy.HDDKkey[3] ^= 1;
        CHECK(EepromSanityCheck(&copy) == EEPROM_EncryptInvalid);
    }
}

void testCrypto(void) {
    testKnownResults();
    testEepromEncryption();
}
