// SPDX-License-Identifier: GPL-2.0-or-later

#include "BootEEPROM.h"
#include "BootHddKey.h"
#include "EEPROMStrings.h"
#include "RecoveryImages.h"
#include "i2c.h"
#include "rc4.h"
#include "stdlib.h"
#include "string.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/modchip/xblastDebug.h"
#include <stddef.h>

EEPROMDATA       eeprom;
EEPROMDATA       origEeprom; // Populated at boot and nowhere else.
EEPROMDATA*      editeeprom;

EEPROMChangeList eepromChangeList;

// Where the checksums start and end
#define FACTORY_SIZE       (offsetof(EEPROMDATA, UNKNOWN3) - offsetof(EEPROMDATA, SerialNumber))
#define USER_SETTINGS_SIZE (offsetof(EEPROMDATA, MemoryTiming) - offsetof(EEPROMDATA, TimeZoneBias) - 1) // Without the last byte of DVDPlaybackKitZone

void BootEepromReadEntireEEPROM() {
    uint8_t* bytes = (uint8_t*)&eeprom;

    for (int i = 0; i < sizeof(EEPROMDATA); i++) {
        bytes[i] = I2CTransmitByteGetReturn(EEPROM_ADDRESS, i);
    }
}

void eepromChangeTrackerInit(void) {
    eepromChangeList.firstChangeEntry = NULL;
}

void assertWriteEEPROM(void) {
    const uint8_t* newBytes  = (const uint8_t*)&eeprom;
    const uint8_t* origBytes = (const uint8_t*)&origEeprom;

    for (int i = 0; i < sizeof(EEPROMDATA); i++) {
        if (newBytes[i] != origBytes[i]) {
            WriteToSMBus(EEPROM_ADDRESS, i, 1, newBytes[i]);
        }
    }
}

/* This algorithm was obtained from the XKUtils 0.2 source released by
 * TeamAssembly under the GNU GPL.
 * Specifically, from XKCRC.cpp
 *
 * Rewritten to ANSI C by David Pye (dmp@davidmpye.dyndns.org)
 *
 * Thanks! */
static void updateChecksum(uint8_t checksum[4], const uint8_t* data, uint32_t length) {
    uint8_t shifted[USER_SETTINGS_SIZE + 4] = {0}; // The biggest one

    // Circle shift input data one byte right
    shifted[0]                              = data[length - 1];
    memcpy(&shifted[1], data, length - 1);

    for (int i = 0; i < 4; i++) {
        uint16_t sum = 0xFFFF;

        for (int position = i; position < length; position += 4) {
            sum -= shifted[position] | (shifted[position + 1] << 8);
        }
        checksum[i] = sum >> 8;
    }
}

void updateFactoryChecksum(EEPROMDATA* eepromPtr) {
    updateChecksum(eepromPtr->Checksum2, eepromPtr->SerialNumber, FACTORY_SIZE);
}

void updateUserChecksum(EEPROMDATA* eepromPtr) {
    updateChecksum(eepromPtr->Checksum3, eepromPtr->TimeZoneBias, USER_SETTINGS_SIZE);
}

void EepromSetVideoStandard(EEPROM_VideoStandard standard) {
    memcpy(eeprom.VideoStandard, &standard, sizeof(eeprom.VideoStandard));
    updateFactoryChecksum(&eeprom);
}

void EepromSetVideoFormat(EEPROM_VidScreenFormat format) {
    eeprom.VideoFlags[2] &= ~(EEPROM_VidScreenWidescreen | EEPROM_VidScreenLetterbox);
    eeprom.VideoFlags[2] |= format;
    updateUserChecksum(&eeprom);
}

void EepromResetUserSettings(void) {
    memset(eeprom.Checksum3, 0xFF, sizeof(eeprom.Checksum3));
    memset(eeprom.TimeZoneBias, 0x00, USER_SETTINGS_SIZE);
}

static bool isGameRegion(uint32_t value) {
    return value == EEPROM_XBERegionNorthAmerica || value == EEPROM_XBERegionJapan || value == EEPROM_XBERegionEuropeAustralia;
}

EEPROM_XBERegion getGameRegionValue(const EEPROMDATA* eepromPtr) {
    DecryptedEEPROM decrypted;

    if (decryptEEPROMData(eepromPtr, &decrypted) != EEPROM_EncryptInvalid && isGameRegion(decrypted.gameRegion)) {
        return decrypted.gameRegion;
    }
    return EEPROM_XBERegionInvalid;
}

// Returns false if the EEPROM can't be decrypted. It isn't changed then: with new data in it, it couldn't be repaired anymore.
bool setGameRegionValue(EEPROM_XBERegion region) {
    DecryptedEEPROM             decrypted;
    const EEPROM_EncryptVersion version = decryptEEPROMData(&eeprom, &decrypted);

    if (version == EEPROM_EncryptInvalid) {
        return false;
    }

    decrypted.gameRegion = region;
    encryptEEPROMData(&decrypted, &eeprom, version);
    return true;
}

EEPROM_EncryptVersion EepromSanityCheck(const EEPROMDATA* eepromPtr) {
    const uint8_t allVideoFlags = EEPROM_VidResolutionEnable720p | EEPROM_VidResolutionEnable1080i | EEPROM_VidResolutionEnable480p |
                                  EEPROM_VidScreenWidescreen | EEPROM_VidScreenLetterbox;
    const uint8_t*              dvdRegion = eepromPtr->DVDPlaybackKitZone;
    uint32_t                    videoStandard;
    DecryptedEEPROM             decrypted;
    const EEPROM_EncryptVersion version = decryptEEPROMData(eepromPtr, &decrypted);

    if (version == EEPROM_EncryptInvalid) {
        return EEPROM_EncryptInvalid;
    }

    debugSPIPrint(DEBUG_EEPROM_DRIVER, "XBE Region = %u\n", decrypted.gameRegion);
    if (isGameRegion(decrypted.gameRegion) == false) {
        return EEPROM_EncryptInvalid;
    }

    memcpy(&videoStandard, eepromPtr->VideoStandard, sizeof(videoStandard));
    debugSPIPrint(DEBUG_EEPROM_DRIVER, "Video Standard = %08X\n", videoStandard);
    if (videoStandard != EEPROM_VideoStandardNTSC_J && videoStandard != EEPROM_VideoStandardNTSC_M && videoStandard != EEPROM_VideoStandardPAL_I) {
        return EEPROM_EncryptInvalid;
    }

    debugSPIPrint(DEBUG_EEPROM_DRIVER, "Video flags = %02X\n", eepromPtr->VideoFlags[2]);
    if (eepromPtr->VideoFlags[2] >= allVideoFlags) { // All of them, or one that isn't known
        return EEPROM_EncryptInvalid;
    }

    debugSPIPrint(DEBUG_EEPROM_DRIVER, "DVD playback zone = %02X %02X %02X %02X\n", dvdRegion[0], dvdRegion[1], dvdRegion[2], dvdRegion[3]);
    if (dvdRegion[0] > EEPROM_DVDRegionAirlines || dvdRegion[1] != 0 || dvdRegion[2] != 0 || dvdRegion[3] != 0) {
        return EEPROM_EncryptInvalid;
    }

    return version;
}

// The hash is the key for the rest
static void cryptData(DecryptedEEPROM* data, EEPROM_EncryptVersion version) {
    uint8_t    key[sizeof(data->hash)];
    RC4Context rc4;

    HMAC_hdd_calculation(version, key, data->hash, sizeof(data->hash), NULL);
    RC4Init(&rc4, key, sizeof(key));
    RC4Crypt(&rc4, data->confounder, sizeof(*data) - sizeof(data->hash));
}

static void calculateHash(uint8_t* hash, const DecryptedEEPROM* decrypted, EEPROM_EncryptVersion version) {
    HMAC_hdd_calculation(version, hash,
                         decrypted->confounder, sizeof(decrypted->confounder),
                         decrypted->HDDKey, sizeof(decrypted->HDDKey) + sizeof(decrypted->gameRegion), NULL);
}

// Each version has another key. The hash is only right with the one it was encrypted with.
EEPROM_EncryptVersion decryptEEPROMData(const EEPROMDATA* eepromPtr, DecryptedEEPROM* decrypted) {
    EEPROM_EncryptVersion result = EEPROM_EncryptInvalid;
    DecryptedEEPROM       data;
    uint8_t               hash[sizeof(data.hash)];

    for (EEPROM_EncryptVersion version = EEPROM_EncryptV1_0; version <= EEPROM_EncryptV1_6; version++) {
        memcpy(&data, eepromPtr, sizeof(data));
        cryptData(&data, version);
        calculateHash(hash, &data, version);
        if (memcmp(data.hash, hash, sizeof(hash)) == 0) {
            result = version;
            break;
        }
    }

    if (decrypted != NULL) {
        memcpy(decrypted, &data, sizeof(data));
    }
    debugSPIPrint(DEBUG_EEPROM_DRIVER, "EEPROM decrypt %s!!   Version value : %u\n", result == EEPROM_EncryptInvalid ? "failure" : "success", result);
    return result;
}

void encryptEEPROMData(const DecryptedEEPROM* decrypted, EEPROMDATA* eepromPtr, EEPROM_EncryptVersion version) {
    DecryptedEEPROM data = *decrypted;

    calculateHash(data.hash, &data, version);
    cryptData(&data, version);
    memcpy(eepromPtr, &data, sizeof(data));
}

const EEPROMDATA* getRecoveryImage(void) {
    XboxMotherboardRevision rev = getMotherboardRevision();

    switch (rev) {
    case XboxMotherboardRevision_1_0:
        return EEPROMimg10;
    case XboxMotherboardRevision_1_1:
    case XboxMotherboardRevision_1_2:
    case XboxMotherboardRevision_1_4:
        return EEPROMimg11;
    case XboxMotherboardRevision_1_6:
        return EEPROMimg16;
    default:
        break;
    }
    return NULL;
}

static void putNewChangeInList(EEPROMChangeList* list, EEPROMChangeEntry_t* change) {
    EEPROMChangeEntry_t* last = list->firstChangeEntry;

    if (last == NULL) {
        list->firstChangeEntry = change;
        return;
    }

    while (last->nextChange != NULL) {
        last = last->nextChange;
    }
    last->nextChange = change;
}

// Without a list, the change is only counted
static uint8_t addChange(EEPROMChangeList* list, EEPROMModItem item, const char* origText, const char* newText) {
    if (list != NULL) {
        EEPROMChangeEntry_t* change = calloc(1, sizeof(EEPROMChangeEntry_t));
        change->eepromModItem       = item;
        change->label               = SettingChangeLabel[item];
        sprintf(change->changeString, "\"%s\" -> \"%s\"", origText, newText);
        putNewChangeInList(list, change);
    }
    return 1;
}

static void bytesToText(char* text, const uint8_t* bytes, int length, const char* separator) {
    for (int i = 0; i < length; i++) {
        text += sprintf(text, "%s%02X", i > 0 ? separator : "", bytes[i]);
    }
}

static uint8_t listEncryptedChanges(EEPROMChangeList* list) {
    const EEPROM_XBERegion origGameRegion = getGameRegionValue(&origEeprom);
    const EEPROM_XBERegion gameRegion     = getGameRegionValue(&eeprom);
    DecryptedEEPROM        original, current;
    uint8_t                nbChanges = 0;

    decryptEEPROMData(&origEeprom, &original);
    decryptEEPROMData(&eeprom, &current);

    if (memcmp(original.HDDKey, current.HDDKey, sizeof(current.HDDKey)) != 0) {
        char origText[2 * sizeof(current.HDDKey) + 1], newText[2 * sizeof(current.HDDKey) + 1];
        bytesToText(origText, original.HDDKey, sizeof(original.HDDKey), "");
        bytesToText(newText, current.HDDKey, sizeof(current.HDDKey), "");
        nbChanges += addChange(list, EEPROMModItem_HDDKkey, origText, newText);
    }

    if (origGameRegion != gameRegion) {
        nbChanges += addChange(list, EEPROMModItem_XBERegion, getGameRegionText(origGameRegion), getGameRegionText(gameRegion));
    }

    return nbChanges;
}

static uint8_t listChecksum2Changes(EEPROMChangeList* list) {
    uint8_t nbChanges = 0;

    if (memcmp(origEeprom.SerialNumber, eeprom.SerialNumber, sizeof(eeprom.SerialNumber)) != 0) {
        // It isn't terminated in the EEPROM
        char origText[sizeof(eeprom.SerialNumber) + 1] = "", newText[sizeof(eeprom.SerialNumber) + 1] = "";
        memcpy(origText, origEeprom.SerialNumber, sizeof(eeprom.SerialNumber));
        memcpy(newText, eeprom.SerialNumber, sizeof(eeprom.SerialNumber));
        nbChanges += addChange(list, EEPROMModItem_SerialNumber, origText, newText);
    }

    if (memcmp(origEeprom.MACAddress, eeprom.MACAddress, sizeof(eeprom.MACAddress)) != 0) {
        char origText[3 * sizeof(eeprom.MACAddress)], newText[3 * sizeof(eeprom.MACAddress)];
        bytesToText(origText, origEeprom.MACAddress, sizeof(eeprom.MACAddress), ":");
        bytesToText(newText, eeprom.MACAddress, sizeof(eeprom.MACAddress), ":");
        nbChanges += addChange(list, EEPROMModItem_MACAddress, origText, newText);
    }

    if (memcmp(origEeprom.VideoStandard, eeprom.VideoStandard, sizeof(eeprom.VideoStandard)) != 0) {
        EEPROM_VideoStandard origStandard, newStandard;
        memcpy(&origStandard, origEeprom.VideoStandard, sizeof(origStandard));
        memcpy(&newStandard, eeprom.VideoStandard, sizeof(newStandard));
        nbChanges += addChange(list, EEPROMModItem_VideoStandard, getVideoStandardText(origStandard), getVideoStandardText(newStandard));
    }

    return nbChanges;
}

static uint8_t listChecksum3Changes(EEPROMChangeList* list) {
    static const struct {
        EEPROMModItem item;
        uint8_t       flag;
    } resolutions[] = {
        { EEPROMModItem_VideoFlags_480p,  EEPROM_VidResolutionEnable480p},
        { EEPROMModItem_VideoFlags_720p,  EEPROM_VidResolutionEnable720p},
        {EEPROMModItem_VideoFlags_1080i, EEPROM_VidResolutionEnable1080i},
    };
    static const uint8_t resetChecksum[4] = {0xFF, 0xFF, 0xFF, 0xFF};
    const uint8_t        origFlags        = origEeprom.VideoFlags[2];
    const uint8_t        newFlags         = eeprom.VideoFlags[2];
    const uint8_t        changedFlags     = origFlags ^ newFlags;
    uint8_t              nbChanges        = 0;

    if (memcmp(eeprom.Checksum3, resetChecksum, sizeof(resetChecksum)) == 0) {
        return addChange(list, EEPROMModItem_UserSettings, "Saved", "Reset");
    }

    if (changedFlags & (EEPROM_VidScreenWidescreen | EEPROM_VidScreenLetterbox)) {
        nbChanges += addChange(list, EEPROMModItem_VideoFlags_Format, getScreenFormatText(origFlags), getScreenFormatText(newFlags));
    }

    for (int i = 0; i < sizeof(resolutions) / sizeof(resolutions[0]); i++) {
        const uint8_t flag = resolutions[i].flag;
        if (changedFlags & flag) {
            nbChanges += addChange(list, resolutions[i].item, (origFlags & flag) ? "Yes" : "No", (newFlags & flag) ? "Yes" : "No");
        }
    }

    if (origEeprom.DVDPlaybackKitZone[0] != eeprom.DVDPlaybackKitZone[0]) {
        nbChanges += addChange(list, EEPROMModItem_DVDPlaybackKitZone, getDVDRegionText(origEeprom.DVDPlaybackKitZone[0]), getDVDRegionText(eeprom.DVDPlaybackKitZone[0]));
    }

    return nbChanges;
}

uint8_t listEEPROMChanges(EEPROMChangeList* list) {
    uint8_t nbChanges = 0;

    // A section is only looked at if its hash or checksum is different
    if (memcmp(origEeprom.HMAC_SHA1_Hash, eeprom.HMAC_SHA1_Hash, sizeof(eeprom.HMAC_SHA1_Hash)) != 0) {
        nbChanges += listEncryptedChanges(list);
    }
    if (memcmp(origEeprom.Checksum2, eeprom.Checksum2, sizeof(eeprom.Checksum2)) != 0) {
        nbChanges += listChecksum2Changes(list);
    }
    if (memcmp(origEeprom.Checksum3, eeprom.Checksum3, sizeof(eeprom.Checksum3)) != 0) {
        nbChanges += listChecksum3Changes(list);
    }

    return nbChanges;
}

void cleanEEPROMSettingsChangeListStruct(EEPROMChangeList* input) {
    EEPROMChangeEntry_t* nextEntry;
    EEPROMChangeEntry_t* curEntry = input->firstChangeEntry;

    while (curEntry != NULL) {
        nextEntry = curEntry->nextChange;
        free(curEntry);
        curEntry = nextEntry;
    }

    input->firstChangeEntry = NULL;
}

static void revertEncryptedField(EEPROMModItem item) {
    DecryptedEEPROM             current, original;
    const EEPROM_EncryptVersion version = decryptEEPROMData(&eeprom, &current);

    if (version == EEPROM_EncryptInvalid || decryptEEPROMData(&origEeprom, &original) == EEPROM_EncryptInvalid) {
        memcpy(&eeprom, &origEeprom, sizeof(current)); // Fields can't be separated
        return;
    }

    if (item == EEPROMModItem_HDDKkey) {
        memcpy(current.HDDKey, original.HDDKey, sizeof(current.HDDKey));
    } else {
        current.gameRegion = original.gameRegion;
    }
    encryptEEPROMData(&current, &eeprom, version);
}

static void revertVideoFlags(const uint8_t mask) {
    eeprom.VideoFlags[2] = (eeprom.VideoFlags[2] & ~mask) | (origEeprom.VideoFlags[2] & mask);
}

// Go back to the value read at boot
void revertEEPROMItem(EEPROMModItem item) {
    switch (item) {
    case EEPROMModItem_HDDKkey:
    case EEPROMModItem_XBERegion:
        revertEncryptedField(item);
        return;
    case EEPROMModItem_SerialNumber:
        memcpy(eeprom.SerialNumber, origEeprom.SerialNumber, sizeof(eeprom.SerialNumber));
        break;
    case EEPROMModItem_MACAddress:
        memcpy(eeprom.MACAddress, origEeprom.MACAddress, sizeof(eeprom.MACAddress));
        break;
    case EEPROMModItem_VideoStandard:
        memcpy(eeprom.VideoStandard, origEeprom.VideoStandard, sizeof(eeprom.VideoStandard));
        break;
    case EEPROMModItem_VideoFlags_Format:
        revertVideoFlags(EEPROM_VidScreenWidescreen | EEPROM_VidScreenLetterbox);
        break;
    case EEPROMModItem_VideoFlags_480p:
        revertVideoFlags(EEPROM_VidResolutionEnable480p);
        break;
    case EEPROMModItem_VideoFlags_720p:
        revertVideoFlags(EEPROM_VidResolutionEnable720p);
        break;
    case EEPROMModItem_VideoFlags_1080i:
        revertVideoFlags(EEPROM_VidResolutionEnable1080i);
        break;
    case EEPROMModItem_DVDPlaybackKitZone:
        memcpy(eeprom.DVDPlaybackKitZone, origEeprom.DVDPlaybackKitZone, sizeof(eeprom.DVDPlaybackKitZone));
        break;
    case EEPROMModItem_UserSettings:
        memcpy(eeprom.Checksum3, origEeprom.Checksum3, sizeof(eeprom.Checksum3));
        memcpy(eeprom.TimeZoneBias, origEeprom.TimeZoneBias, USER_SETTINGS_SIZE);
        return;
    default:
        return;
    }

    if (item < EEPROMModItem_VideoFlags_Format) {
        updateFactoryChecksum(&eeprom);
    } else {
        updateUserChecksum(&eeprom);
    }
}

const char* getGameRegionText(EEPROM_XBERegion gameRegion) {
    // The value may come straight from a blank or corrupt EEPROM
    if ((uint32_t)gameRegion >= sizeof(Gameregiontext) / sizeof(Gameregiontext[0])) {
        return Gameregiontext[EEPROM_XBERegionInvalid];
    }
    return Gameregiontext[gameRegion];
}

const char* getDVDRegionText(EEPROM_DVDRegion dvdRegion) {
    if ((uint32_t)dvdRegion >= sizeof(DVDregiontext) / sizeof(DVDregiontext[0])) {
        return "Unknown";
    }
    return DVDregiontext[dvdRegion];
}

const char* getVideoStandardText(EEPROM_VideoStandard vidStandard) {
    // Re-use XBE region strings as they are the same
    switch (vidStandard) {
    case EEPROM_VideoStandardNTSC_M:
        return Gameregiontext[EEPROM_XBERegionNorthAmerica];
    case EEPROM_VideoStandardNTSC_J:
        return Gameregiontext[EEPROM_XBERegionJapan];
    case EEPROM_VideoStandardPAL_I:
        return Gameregiontext[EEPROM_XBERegionEuropeAustralia];
    case EEPROM_VideoStandardInvalid:
        /* Fall through */
    default:
        break;
    }

    return Gameregiontext[EEPROM_XBERegionInvalid];
}

// Other video flags are ignored
const char* getScreenFormatText(EEPROM_VidScreenFormat vidFormat) {
    if (vidFormat & EEPROM_VidScreenWidescreen) {
        return Vidformattext[1];
    }
    if (vidFormat & EEPROM_VidScreenLetterbox) {
        return Vidformattext[2];
    }
    return Vidformattext[0];
}
