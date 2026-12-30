// SPDX-License-Identifier: GPL-2.0-or-later

#include "BootEEPROM.h"
#include "EEPROMStrings.h"
#include "EepromEditMenuActions.h"
#include "SystemMenuActions.h"
#include "ToolsMenuActions.h"
#include "damage.h"
#include "fakes.h"
#include "string.h"
#include "tests.h"

static void changeHDDKey(void) {
    DecryptedEEPROM             decrypted;
    const EEPROM_EncryptVersion version = decryptEEPROMData(&eeprom, &decrypted);

    decrypted.HDDKey[9] ^= 0x5A;
    encryptEEPROMData(&decrypted, &eeprom, version);
}

static void changeItem(EEPROMModItem item) {
    switch (item) {
    case EEPROMModItem_HDDKkey:
        changeHDDKey();
        break;
    case EEPROMModItem_XBERegion:
        setGameRegionValue(getGameRegionValue(&eeprom) == EEPROM_XBERegionJapan ? EEPROM_XBERegionNorthAmerica : EEPROM_XBERegionJapan);
        break;
    case EEPROMModItem_SerialNumber:
        eeprom.SerialNumber[11] ^= 1;
        break;
    case EEPROMModItem_MACAddress:
        eeprom.MACAddress[5] ^= 1;
        break;
    case EEPROMModItem_VideoStandard:
        EepromSetVideoStandard(EEPROM_VideoStandardPAL_I);
        break;
    case EEPROMModItem_VideoFlags_Format:
        EepromSetVideoFormat(EEPROM_VidScreenWidescreen);
        break;
    case EEPROMModItem_VideoFlags_480p:
        eeprom.VideoFlags[2] ^= EEPROM_VidResolutionEnable480p;
        break;
    case EEPROMModItem_VideoFlags_720p:
        eeprom.VideoFlags[2] ^= EEPROM_VidResolutionEnable720p;
        break;
    case EEPROMModItem_VideoFlags_1080i:
        eeprom.VideoFlags[2] ^= EEPROM_VidResolutionEnable1080i;
        break;
    case EEPROMModItem_DVDPlaybackKitZone:
        eeprom.DVDPlaybackKitZone[0] = 4;
        break;
    default:
        wipeEEPromUserSettings(NULL);
        return;
    }
    updateFactoryChecksum(&eeprom);
    updateUserChecksum(&eeprom);
}

static bool isOriginal(void) {
    return memcmp(&eeprom, &origEeprom, sizeof(EEPROMDATA)) == 0;
}

static void testSingleChanges(void) {
    startTest("EEPROM: each change is listed once and can be reverted");
    for (EEPROMModItem item = 0; item < EEPROMModItem_Count; item++) {
        resetXbox(NO_MODCHIP, false);
        CHECK(listEEPROMChanges(NULL) == 0);

        changeItem(item);
        clearEEPROMChanges(&eepromChangeList);
        CHECK(listEEPROMChanges(&eepromChangeList) == 1);
        CHECK(eepromChangeList.firstChangeEntry != NULL && eepromChangeList.firstChangeEntry->nextChange == NULL);
        if (eepromChangeList.firstChangeEntry != NULL) {
            CHECK(eepromChangeList.firstChangeEntry->eepromModItem == item);
            CHECK(strcmp(eepromChangeList.firstChangeEntry->label, SettingChangeLabel[item]) == 0);
        }

        revertEEPROMItem(item);
        CHECK(isOriginal());
    }
}

static void testAllChanges(void) {
    startTest("EEPROM: reverting one change keeps the others");
    resetXbox(NO_MODCHIP, false);
    for (EEPROMModItem item = 0; item < EEPROMModItem_UserSettings; item++) {
        changeItem(item);
    }
    for (int left = EEPROMModItem_UserSettings; left > 0; left--) {
        CHECK(listEEPROMChanges(NULL) == left);
        CHECK(EepromSanityCheck(&eeprom) != EEPROM_EncryptInvalid);
        revertEEPROMItem(left - 1);
    }
    CHECK(isOriginal());
}

static void checkText(EEPROMModItem item, const char* expected) {
    const EEPROMChangeEntry_t* change = eepromChangeList.firstChangeEntry;
    while (change != NULL && change->eepromModItem != item) {
        change = change->nextChange;
    }
    CHECK(change != NULL && strcmp(change->changeString, expected) == 0);
}

static void testAllTexts(void) {
    EEPROMChangeList otherList = {0};

    startTest("EEPROM: text of every change, in the list that was asked for");
    resetXbox(NO_MODCHIP, false);
    setGameRegionValue(EEPROM_XBERegionNorthAmerica);
    memcpy(eeprom.SerialNumber, "123456789012", 12);
    memcpy(eeprom.MACAddress, "\x00\x50\xF2\x0A\xBC\xDE", 6);
    EepromSetVideoStandard(EEPROM_VideoStandardNTSC_M);
    eeprom.VideoFlags[2]         = EEPROM_VidScreenLetterbox | EEPROM_VidResolutionEnable720p;
    eeprom.DVDPlaybackKitZone[0] = 1;
    updateUserChecksum(&eeprom);
    memcpy(&origEeprom, &eeprom, sizeof(EEPROMDATA));

    changeHDDKey();
    setGameRegionValue(EEPROM_XBERegionEuropeAustralia);
    memcpy(eeprom.SerialNumber, "210987654321", 12);
    memcpy(eeprom.MACAddress, "\x00\x50\xF2\xFF\x00\x01", 6);
    EepromSetVideoStandard(EEPROM_VideoStandardNTSC_J);
    eeprom.VideoFlags[2]         = EEPROM_VidScreenWidescreen | EEPROM_VidResolutionEnable480p | EEPROM_VidResolutionEnable1080i;
    eeprom.DVDPlaybackKitZone[0] = 8;
    updateUserChecksum(&eeprom);

    clearEEPROMChanges(&eepromChangeList);
    CHECK(listEEPROMChanges(&eepromChangeList) == EEPROMModItem_UserSettings);
    checkText(EEPROMModItem_XBERegion, "\"NTSC-U\" -> \"PAL\"");
    checkText(EEPROMModItem_SerialNumber, "\"123456789012\" -> \"210987654321\"");
    checkText(EEPROMModItem_MACAddress, "\"00:50:F2:0A:BC:DE\" -> \"00:50:F2:FF:00:01\"");
    checkText(EEPROMModItem_VideoStandard, "\"NTSC-U\" -> \"NTSC-J\"");
    checkText(EEPROMModItem_VideoFlags_Format, "\"Letterbox\" -> \"Widescreen\"");
    checkText(EEPROMModItem_VideoFlags_480p, "\"No\" -> \"Yes\"");
    checkText(EEPROMModItem_VideoFlags_720p, "\"Yes\" -> \"No\"");
    checkText(EEPROMModItem_VideoFlags_1080i, "\"No\" -> \"Yes\"");
    checkText(EEPROMModItem_DVDPlaybackKitZone, "\"USA (1)\" -> \"Airlines (8)\"");

    clearEEPROMChanges(&eepromChangeList);
    CHECK(listEEPROMChanges(&otherList) == EEPROMModItem_UserSettings);
    CHECK(eepromChangeList.firstChangeEntry == NULL && otherList.firstChangeEntry != NULL);
    clearEEPROMChanges(&otherList);

    wipeEEPromUserSettings(NULL);
    listEEPROMChanges(&eepromChangeList);
    checkText(EEPROMModItem_UserSettings, "\"Saved\" -> \"Reset\"");
}

static void testTexts(void) {
    static const char hexDigits[] = "0123456789ABCDEF";
    DecryptedEEPROM   decrypted;
    char              expected[80] = "";

    startTest("EEPROM: text of the changes");
    resetXbox(NO_MODCHIP, false);
    changeHDDKey();
    for (int i = 0; i < 2; i++) {
        char* text = &expected[i ? 38 : 0];
        decryptEEPROMData(i ? &eeprom : &origEeprom, &decrypted);
        text[0] = '"';
        for (int j = 0; j < 16; j++) {
            const uint8_t value = decrypted.HDDKey[j];
            text[1 + j * 2]     = hexDigits[value >> 4];
            text[2 + j * 2]     = hexDigits[value & 15];
        }
        strcpy(&text[33], i ? "\"" : "\" -> ");
    }
    clearEEPROMChanges(&eepromChangeList);
    listEEPROMChanges(&eepromChangeList);
    CHECK(strcmp(eepromChangeList.firstChangeEntry->changeString, expected) == 0);

    // It isn't terminated in the EEPROM
    resetXbox(NO_MODCHIP, false);
    memcpy(origEeprom.SerialNumber, "111111111111", 12);
    memcpy(eeprom.SerialNumber, "222222222222", 12);
    updateFactoryChecksum(&eeprom);
    clearEEPROMChanges(&eepromChangeList);
    listEEPROMChanges(&eepromChangeList);
    CHECK(strcmp(eepromChangeList.firstChangeEntry->changeString, "\"111111111111\" -> \"222222222222\"") == 0);
}

static bool hasValidChecksums(const EEPROMDATA* data) {
    EEPROMDATA copy = *data;

    updateFactoryChecksum(&copy);
    updateUserChecksum(&copy);
    return memcmp(&copy, data, sizeof(copy)) == 0;
}

// Compares everything but one field, and what protects it
static bool isOnlyChange(const EEPROMDATA* edited, uint32_t offset, uint32_t size) {
    EEPROMDATA copy;

    memcpy(&copy, edited, sizeof(copy));
    memcpy((uint8_t*)&copy + offset, (uint8_t*)&eeprom + offset, size);
    memcpy(copy.Checksum2, eeprom.Checksum2, sizeof(copy.Checksum2));
    return memcmp(&copy, &eeprom, sizeof(copy)) == 0;
}

static void testEditors(void) {
    static const uint8_t newBytes[] = {0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF, 0xFE, 0xDC, 0xBA, 0x98, 0x76, 0x54, 0x32, 0x10};
    EEPROMDATA           edited;

    startTest("EEPROM editor: serial number, MAC address and online key");
    resetXbox(NO_MODCHIP, false);
    updateFactoryChecksum(&eeprom);
    editeeprom = &edited;

    memcpy(eeprom.SerialNumber, "111122223333", 12);
    updateFactoryChecksum(&eeprom);
    memcpy(&edited, &eeprom, sizeof(edited));
    typedText = "012345678901";
    editSerialNumber(NULL);
    CHECK(strcmp(editedText, "111122223333") == 0);
    CHECK(memcmp(edited.SerialNumber, "012345678901", 12) == 0 && hasValidChecksums(&edited));
    CHECK(isOnlyChange(&edited, offsetof(EEPROMDATA, SerialNumber), 12));

    memcpy(&edited, &eeprom, sizeof(edited));
    typedText = "0123456789AB";
    editMACAddress(NULL);
    CHECK(memcmp(edited.MACAddress, newBytes, 6) == 0 && hasValidChecksums(&edited));
    CHECK(isOnlyChange(&edited, offsetof(EEPROMDATA, MACAddress), 6));

    memcpy(&edited, &eeprom, sizeof(edited));
    typedText = "0123456789ABCDEFFEDCBA9876543210";
    editOnlineKey(NULL);
    CHECK(memcmp(edited.OnlineKey, newBytes, 16) == 0 && hasValidChecksums(&edited));
    CHECK(isOnlyChange(&edited, offsetof(EEPROMDATA, OnlineKey), 16));

    // A blank chip. There's no serial number to start from.
    memset(edited.SerialNumber, 0xFF, sizeof(edited.SerialNumber));
    typedText = NULL;
    editSerialNumber(NULL);
    CHECK(editedText[0] == '\0' && edited.SerialNumber[0] == 0xFF);
    editeeprom = NULL;
}

static void bytesToHex(char* text, const uint8_t* bytes) {
    for (int i = 0; i < 16; i++) {
        sprintf(&text[i * 2], "%02X", bytes[i]);
    }
}

static void testHDDKeyEditor(void) {
    static const XboxMotherboardRevision revisions[] = {XboxMotherboardRevision_1_0, XboxMotherboardRevision_1_4, XboxMotherboardRevision_1_6};
    EEPROMDATA                           edited;
    DecryptedEEPROM                      before, after;
    char                                 oldKey[33];

    startTest("EEPROM editor: HDD key of each console version");
    editeeprom = &edited;
    for (int i = 0; i < sizeof(revisions) / sizeof(revisions[0]); i++) {
        resetXbox(NO_MODCHIP, false);
        xbox.revision = revisions[i];
        memcpy(&edited, getRecoveryImage(), sizeof(edited));
        const EEPROM_EncryptVersion version = decryptEEPROMData(&edited, &before);
        bytesToHex(oldKey, before.HDDKey);

        typedText = "0123456789ABCDEFFEDCBA9876543210";
        editHDDKey(NULL);
        CHECK(strcmp(editedText, oldKey) == 0);
        CHECK(contains(screen, "old key"));
        CHECK(EepromSanityCheck(&edited) == version);
        CHECK(decryptEEPROMData(&edited, &after) == version);
        CHECK(memcmp(after.HDDKey, "\x01\x23\x45\x67\x89\xAB\xCD\xEF\xFE\xDC\xBA\x98\x76\x54\x32\x10", 16) == 0);
        CHECK(memcmp(after.confounder, before.confounder, 8) == 0);
        CHECK(after.gameRegion == before.gameRegion);
        CHECK(memcmp(edited.Checksum2, getRecoveryImage()->Checksum2, sizeof(edited) - 0x30) == 0);

        // Typing the old one gives the same EEPROM
        typedText = oldKey;
        editHDDKey(NULL);
        CHECK(memcmp(&edited, getRecoveryImage(), sizeof(edited)) == 0);
    }

    // Can't be encrypted without knowing how it was
    edited.HMAC_SHA1_Hash[0] ^= 1;
    memcpy(&eeprom, &edited, sizeof(edited));
    editedText[0] = '\0';
    clearScreen();
    editHDDKey(NULL);
    CHECK(contains(screen, "can't be decrypted") && editedText[0] == '\0');
    CHECK(memcmp(&edited, &eeprom, sizeof(edited)) == 0);
    editeeprom = NULL;
}

static void testRefusedEdits(void) {
    static void (*const editors[])(void*) = {editSerialNumber, editMACAddress, editHDDKey, editOnlineKey};
    EEPROMDATA edited;

    startTest("EEPROM editor: cancelled or too short");
    resetXbox(NO_MODCHIP, false);
    memcpy(&edited, &eeprom, sizeof(edited));
    editeeprom = &edited;
    for (int i = 0; i < sizeof(editors) / sizeof(editors[0]); i++) {
        clearScreen();
        typedText = NULL;
        editors[i](NULL);
        CHECK(contains(screen, "Exactly") == false);
        typedText = "12345678901";
        editors[i](NULL);
        CHECK(contains(screen, i == 0 ? "Exactly 12 digits" : i == 1 ? "Exactly 12 characters"
                                                                     : "Exactly 32 characters"));
        CHECK(memcmp(&edited, &eeprom, sizeof(edited)) == 0);
    }

    isDialogRefused = true;
    typedText       = "0123456789ABCDEFFEDCBA9876543210";
    editHDDKey(NULL);
    isDialogRefused = false;
    CHECK(memcmp(&edited, &eeprom, sizeof(edited)) == 0);
    editeeprom = NULL;
}

static void testDamagedRegion(void) {
    EEPROMDATA damaged, edited;
    char       text[20] = "";

    startTest("EEPROM: the game region of a damaged one can't be changed");
    resetXbox(NO_MODCHIP, false);
    memcpy(&eeprom, getRecoveryImage(), sizeof(eeprom));
    eeprom.HDDKkey[2] ^= 1;
    memcpy(&damaged, &eeprom, sizeof(damaged));

    CHECK(getGameRegionValue(&eeprom) == EEPROM_XBERegionInvalid);
    CHECK(setGameRegionValue(EEPROM_XBERegionJapan) == false);
    incrementGameRegion(text);
    CHECK(contains(screen, "The EEPROM is damaged") && strcmp(text, "Unknown/Error") == 0);
    clearScreen();
    decrementGameRegion(text);
    CHECK(contains(screen, "The EEPROM is damaged") && strcmp(text, "Unknown/Error") == 0);
    CHECK(memcmp(&eeprom, &damaged, sizeof(eeprom)) == 0);

    // So this still works
    editeeprom = &edited;
    memcpy(&edited, &eeprom, sizeof(edited));
    bruteForceFixDisplayresult(NULL);
    CHECK(contains(screen, "Successfully fixed") && memcmp(&edited, getRecoveryImage(), sizeof(edited)) == 0);
    editeeprom = NULL;
}

static void testRegions(void) {
    static const char* const names[] = {"NTSC-J", "PAL", "NTSC-U"};
    char                     text[20];

    startTest("EEPROM: changing the game region");
    resetXbox(NO_MODCHIP, false);
    memcpy(&eeprom, getRecoveryImage(), sizeof(eeprom));
    CHECK(setGameRegionValue(EEPROM_XBERegionNorthAmerica));
    for (int i = 0; i < 3; i++) {
        incrementGameRegion(text);
        CHECK(strcmp(text, names[i]) == 0 && EepromSanityCheck(&eeprom) != EEPROM_EncryptInvalid);
    }
    for (int i = 1; i >= -1; i--) {
        decrementGameRegion(text);
        CHECK(strcmp(text, names[(i + 3) % 3]) == 0 && EepromSanityCheck(&eeprom) != EEPROM_EncryptInvalid);
    }
    CHECK(contains(screen, "damaged") == false);
}

static bool isRefused(const uint8_t* image, uint32_t size, const char* reason) {
    clearScreen();
    return loadEEPROMImage(image, size, true) == false && contains(screen, reason) && editeeprom->SerialNumber[0] == 0xFF;
}

static void testLoadImage(void) {
    const uint8_t* const image = (const uint8_t*)&eeprom;
    EEPROMDATA           edited;

    startTest("EEPROM editor: loading an image");
    resetXbox(NO_MODCHIP, false);
    memset(&edited, 0xFF, sizeof(edited));
    editeeprom = &edited;
    CHECK(isRefused(NULL, sizeof(eeprom), "Unknown EEPROM error."));
    CHECK(isRefused(image, sizeof(eeprom) - 1, "EEPROM image file size wrong."));
    eeprom.DVDPlaybackKitZone[0] = EEPROM_DVDRegionAirlines + 1;
    CHECK(isRefused(image, sizeof(eeprom), "Invalid EEPROM image file."));
    eeprom.DVDPlaybackKitZone[0] = 0;

    // The checksums are repaired, and nothing is shown if it isn't asked
    clearScreen();
    CHECK(loadEEPROMImage(image, sizeof(eeprom), false) && screen[0] == '\0');
    CHECK(hasValidChecksums(&edited));

    // From another console: same values, encrypted for this one
    memcpy(&eeprom, getRecoveryImage(), sizeof(eeprom));
    xbox.revision = xbox.revision == XboxMotherboardRevision_1_6 ? XboxMotherboardRevision_1_0 : XboxMotherboardRevision_1_6;
    CHECK(loadEEPROMImage(image, sizeof(eeprom), true) && contains(screen, "EEPROM versions mismatch!"));
    DecryptedEEPROM original, loaded;
    CHECK(decryptEEPROMData(&eeprom, &original) != decryptEEPROMData(&edited, &loaded));
    CHECK(EepromSanityCheck(&edited) != EEPROM_EncryptInvalid && memcmp(original.HDDKey, loaded.HDDKey, 16) == 0);
    editeeprom = NULL;
}

// The generic images already had their checksums, so they weren't calculated by this code
static void testChecksums(void) {
    static const XboxMotherboardRevision revisions[] = {XboxMotherboardRevision_1_0, XboxMotherboardRevision_1_4, XboxMotherboardRevision_1_6};

    startTest("EEPROM: checksums");
    for (int i = 0; i < 3; i++) {
        resetXbox(NO_MODCHIP, false);
        xbox.revision   = revisions[i];
        EEPROMDATA copy = *getRecoveryImage();
        updateFactoryChecksum(&copy);
        CHECK(memcmp(copy.Checksum2, getRecoveryImage()->Checksum2, 4) == 0);
        updateUserChecksum(&copy);
        CHECK(memcmp(copy.Checksum3, getRecoveryImage()->Checksum3, 4) == 0);
    }
}

static void testLastResort(void) {
    EEPROMDATA edited;

    startTest("EEPROM editor: last resort recovery shows if it worked");
    resetXbox(NO_MODCHIP, false);
    memset(&edited, 0xFF, sizeof(edited));
    editeeprom = &edited;
    LastResortRecovery(NULL);
    CHECK(contains(screen, "Last resort recovery") && contains(screen, "successfully loaded") && contains(screen, "Press "));
    CHECK(EepromSanityCheck(&edited) != EEPROM_EncryptInvalid);

    memset(&edited, 0xFF, sizeof(edited));
    xbox.revision = XboxMotherboardRevision_UNKNOWN;
    clearScreen();
    LastResortRecovery(NULL);
    CHECK(contains(screen, "Error!") && contains(screen, "Press ") && edited.SerialNumber[0] == 0xFF);
    editeeprom = NULL;
}

static void testNoMemory(void) {
    startTest("EEPROM: not enough memory");
    resetXbox(NO_MODCHIP, false);
    changeItem(EEPROMModItem_SerialNumber);
    changeItem(EEPROMModItem_MACAddress);
    clearEEPROMChanges(&eepromChangeList);
    failingAllocation = 1;
    CHECK(listEEPROMChanges(&eepromChangeList) == 2);
    CHECK(eepromChangeList.firstChangeEntry != NULL && eepromChangeList.firstChangeEntry->nextChange == NULL);
    clearEEPROMChanges(&eepromChangeList);

    for (int i = 0; i < 2; i++) {
        const EEPROMDATA old = eeprom;

        clearScreen();
        failingAllocation = 1;
        (i == 0 ? warningDisplayEepromEditMenu : restoreEEPromFromFlash)(NULL);
        CHECK(failingAllocation == 0 && editeeprom == NULL && contains(screen, "Not enough memory.") && menusShown[0] == '\0');
        CHECK(memcmp(&old, &eeprom, sizeof(old)) == 0);
    }
}

static void testDamagedData(void) {
    startTest("EEPROM: random data");
    resetXbox(NO_MODCHIP, false);
    for (int i = 0; i < 2000; i++) {
        startRandom(i);
        for (int left = 1 + pickRandom(20); left > 0; left--) {
            uint8_t* const data                  = (uint8_t*)(pickRandom(2) == 0 ? &eeprom : &origEeprom);

            data[pickRandom(sizeof(EEPROMDATA))] = pickRandom(256);
        }
        EepromSanityCheck(&eeprom);
        listEEPROMChanges(&eepromChangeList);
        clearEEPROMChanges(&eepromChangeList);
        revertEEPROMItem(pickRandom(EEPROMModItem_Count));
    }
}

void testEeprom(void) {
    testSingleChanges();
    testAllChanges();
    testTexts();
    testAllTexts();
    testEditors();
    testHDDKeyEditor();
    testRefusedEdits();
    testDamagedRegion();
    testRegions();
    testLastResort();
    testNoMemory();
    testDamagedData();
    testLoadImage();
    testChecksums();
}
