// SPDX-License-Identifier: GPL-2.0-or-later

#include "BootEEPROM.h"
#include "EEPROMStrings.h"
#include "EepromEditMenuActions.h"
#include "SystemMenuActions.h"
#include "ToolsMenuActions.h"
#include "fakes.h"
#include "string.h"
#include "tests.h"

static void changeHDDKey(void) {
    uint8_t                     decrypted[0x30];
    const EEPROM_EncryptVersion version = decryptEEPROMData((uint8_t*)&eeprom, decrypted);

    decrypted[offsetof(EEPROMDATA, HDDKkey) + 9] ^= 0x5A;
    encryptEEPROMData(decrypted, &eeprom, version);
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
    EepromCRC(eeprom.Checksum2, eeprom.SerialNumber, 0x28);
    EepromCRC(eeprom.Checksum3, eeprom.TimeZoneBias, 0x5b);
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
        cleanEEPROMSettingsChangeListStruct(&eepromChangeList);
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
    EepromCRC(eeprom.Checksum3, eeprom.TimeZoneBias, 0x5b);
    memcpy(&origEeprom, &eeprom, sizeof(EEPROMDATA));

    changeHDDKey();
    setGameRegionValue(EEPROM_XBERegionEuropeAustralia);
    memcpy(eeprom.SerialNumber, "210987654321", 12);
    memcpy(eeprom.MACAddress, "\x00\x50\xF2\xFF\x00\x01", 6);
    EepromSetVideoStandard(EEPROM_VideoStandardNTSC_J);
    eeprom.VideoFlags[2]         = EEPROM_VidScreenWidescreen | EEPROM_VidResolutionEnable480p | EEPROM_VidResolutionEnable1080i;
    eeprom.DVDPlaybackKitZone[0] = 8;
    EepromCRC(eeprom.Checksum3, eeprom.TimeZoneBias, 0x5b);

    cleanEEPROMSettingsChangeListStruct(&eepromChangeList);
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

    cleanEEPROMSettingsChangeListStruct(&eepromChangeList);
    CHECK(listEEPROMChanges(&otherList) == EEPROMModItem_UserSettings);
    CHECK(eepromChangeList.firstChangeEntry == NULL && otherList.firstChangeEntry != NULL);
    cleanEEPROMSettingsChangeListStruct(&otherList);

    wipeEEPromUserSettings(NULL);
    listEEPROMChanges(&eepromChangeList);
    checkText(EEPROMModItem_UserSettings, "\"Saved\" -> \"Reset\"");
}

static void testTexts(void) {
    static const char hexDigits[] = "0123456789ABCDEF";
    uint8_t           decrypted[0x30];
    char              expected[80] = "";

    startTest("EEPROM: text of the changes");
    resetXbox(NO_MODCHIP, false);
    changeHDDKey();
    for (int i = 0; i < 2; i++) {
        char* text = &expected[i ? 38 : 0];
        decryptEEPROMData((uint8_t*)(i ? &eeprom : &origEeprom), decrypted);
        text[0] = '"';
        for (int j = 0; j < 16; j++) {
            const uint8_t value = decrypted[offsetof(EEPROMDATA, HDDKkey) + j];
            text[1 + j * 2]     = hexDigits[value >> 4];
            text[2 + j * 2]     = hexDigits[value & 15];
        }
        strcpy(&text[33], i ? "\"" : "\" -> ");
    }
    cleanEEPROMSettingsChangeListStruct(&eepromChangeList);
    listEEPROMChanges(&eepromChangeList);
    CHECK(strcmp(eepromChangeList.firstChangeEntry->changeString, expected) == 0);

    // It isn't terminated in the EEPROM
    resetXbox(NO_MODCHIP, false);
    memcpy(origEeprom.SerialNumber, "111111111111", 12);
    memcpy(eeprom.SerialNumber, "222222222222", 12);
    EepromCRC(eeprom.Checksum2, eeprom.SerialNumber, 0x28);
    cleanEEPROMSettingsChangeListStruct(&eepromChangeList);
    listEEPROMChanges(&eepromChangeList);
    CHECK(strcmp(eepromChangeList.firstChangeEntry->changeString, "\"111111111111\" -> \"222222222222\"") == 0);
}

static bool hasValidChecksums(EEPROMDATA* data) {
    uint8_t checksum[4];

    EepromCRC(checksum, data->SerialNumber, 0x28);
    if (memcmp(checksum, data->Checksum2, sizeof(checksum)) != 0) {
        return false;
    }
    EepromCRC(checksum, data->TimeZoneBias, 0x5b);
    return memcmp(checksum, data->Checksum3, sizeof(checksum)) == 0;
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
    EepromCRC(eeprom.Checksum2, eeprom.SerialNumber, 0x28);
    editeeprom = &edited;

    memcpy(eeprom.SerialNumber, "111122223333", 12);
    EepromCRC(eeprom.Checksum2, eeprom.SerialNumber, 0x28);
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
    uint8_t                              before[0x30], after[0x30];
    char                                 oldKey[33];

    startTest("EEPROM editor: HDD key of each console version");
    editeeprom = &edited;
    for (int i = 0; i < sizeof(revisions) / sizeof(revisions[0]); i++) {
        resetXbox(NO_MODCHIP, false);
        xbox.revision = revisions[i];
        memcpy(&edited, getRecoveryImage(), sizeof(edited));
        const EEPROM_EncryptVersion version = decryptEEPROMData((uint8_t*)&edited, before);
        bytesToHex(oldKey, &before[offsetof(EEPROMDATA, HDDKkey)]);

        typedText = "0123456789ABCDEFFEDCBA9876543210";
        editHDDKey(NULL);
        CHECK(strcmp(editedText, oldKey) == 0);
        CHECK(contains(screen, "old key"));
        CHECK(EepromSanityCheck(&edited) == version);
        CHECK(decryptEEPROMData((uint8_t*)&edited, after) == version);
        CHECK(memcmp(&after[offsetof(EEPROMDATA, HDDKkey)], "\x01\x23\x45\x67\x89\xAB\xCD\xEF\xFE\xDC\xBA\x98\x76\x54\x32\x10", 16) == 0);
        CHECK(memcmp(&after[offsetof(EEPROMDATA, Confounder)], &before[offsetof(EEPROMDATA, Confounder)], 8) == 0);
        CHECK(memcmp(&after[offsetof(EEPROMDATA, XBERegion)], &before[offsetof(EEPROMDATA, XBERegion)], 4) == 0);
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
}
