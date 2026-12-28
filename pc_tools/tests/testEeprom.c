#include "BootEEPROM.h"
#include "EEPROMStrings.h"
#include "ToolsMenuActions.h"
#include "fakes.h"
#include "string.h"
#include "tests.h"

static void changeHDDKey(void) {
    unsigned char               decrypted[0x30];
    const EEPROM_EncryptVersion version = decryptEEPROMData((unsigned char *)&eeprom, decrypted);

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
        CHECK(generateEEPROMChangeList(false, NULL) == 0);

        changeItem(item);
        cleanEEPROMSettingsChangeListStruct(&eepromChangeList);
        CHECK(generateEEPROMChangeList(true, &eepromChangeList) == 1);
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
        CHECK(generateEEPROMChangeList(false, NULL) == left);
        CHECK(EepromSanityCheck(&eeprom) != EEPROM_EncryptInvalid);
        revertEEPROMItem(left - 1);
    }
    CHECK(isOriginal());
}

static void checkText(EEPROMModItem item, const char *expected) {
    const EEPROMChangeEntry_t *change = eepromChangeList.firstChangeEntry;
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
    CHECK(generateEEPROMChangeList(true, &eepromChangeList) == EEPROMModItem_UserSettings);
    CHECK(eepromChangeList.changeCount == EEPROMModItem_UserSettings);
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
    CHECK(generateEEPROMChangeList(true, &otherList) == EEPROMModItem_UserSettings);
    CHECK(eepromChangeList.firstChangeEntry == NULL && otherList.firstChangeEntry != NULL);
    cleanEEPROMSettingsChangeListStruct(&otherList);

    wipeEEPromUserSettings(NULL);
    generateEEPROMChangeList(true, &eepromChangeList);
    checkText(EEPROMModItem_UserSettings, "\"Saved\" -> \"Reset\"");
}

static void testTexts(void) {
    static const char hexDigits[] = "0123456789ABCDEF";
    unsigned char     decrypted[0x30];
    char              expected[80] = "";

    startTest("EEPROM: text of the changes");
    resetXbox(NO_MODCHIP, false);
    changeHDDKey();
    for (int i = 0; i < 2; i++) {
        char *text = &expected[i ? 38 : 0];
        decryptEEPROMData((unsigned char *)(i ? &eeprom : &origEeprom), decrypted);
        text[0] = '"';
        for (int j = 0; j < 16; j++) {
            const unsigned char value = decrypted[offsetof(EEPROMDATA, HDDKkey) + j];
            text[1 + j * 2]           = hexDigits[value >> 4];
            text[2 + j * 2]           = hexDigits[value & 15];
        }
        strcpy(&text[33], i ? "\"" : "\" -> ");
    }
    cleanEEPROMSettingsChangeListStruct(&eepromChangeList);
    generateEEPROMChangeList(true, &eepromChangeList);
    CHECK(strcmp(eepromChangeList.firstChangeEntry->changeString, expected) == 0);

    // It isn't terminated in the EEPROM
    resetXbox(NO_MODCHIP, false);
    memcpy(origEeprom.SerialNumber, "111111111111", 12);
    memcpy(eeprom.SerialNumber, "222222222222", 12);
    EepromCRC(eeprom.Checksum2, eeprom.SerialNumber, 0x28);
    cleanEEPROMSettingsChangeListStruct(&eepromChangeList);
    generateEEPROMChangeList(true, &eepromChangeList);
    CHECK(strcmp(eepromChangeList.firstChangeEntry->changeString, "\"111111111111\" -> \"222222222222\"") == 0);
}

void testEeprom(void) {
    testSingleChanges();
    testAllChanges();
    testTexts();
    testAllTexts();
}
