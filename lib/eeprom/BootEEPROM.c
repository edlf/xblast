/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#include "BootEEPROM.h"
#include "BootHddKey.h"
#include "EEPROMStrings.h"
#include "RecoveryImages.h"
#include "boot.h"
#include "cromwell.h"
#include "i2c.h"
#include "lib/LPCMod/xblastDebug.h"
#include "rc4.h"
#include "stdlib.h"
#include "string.h"
#include "xblast/HardwareIdentifier.h"
#include <stddef.h>

EEPROMDATA       eeprom;
EEPROMDATA       origEeprom; // Populated at boot and nowhere else.
EEPROMDATA      *editeeprom;

EEPROMChangeList eepromChangeList;

static void      putNewChangeInList(EEPROMChangeList *list, EEPROMChangeEntry_t *change);

void             BootEepromReadEntireEEPROM() {
    unsigned char *pb = (unsigned char *)&eeprom;
    for (int i = 0; i < sizeof(EEPROMDATA); i++) {
        *pb++ = I2CTransmitByteGetReturn(0x54, i);
    }
}

void eepromChangeTrackerInit(void) {
    eepromChangeList.changeCount      = 0;
    eepromChangeList.firstChangeEntry = NULL;
}

static void BootEepromReloadEEPROM(EEPROMDATA *realeeprom) {
    memcpy(realeeprom, &origEeprom, sizeof(EEPROMDATA));
}

static void BootEepromCompareAndWriteEEPROM(EEPROMDATA *realeeprom) {
    unsigned char *pb = (unsigned char *)&eeprom;
    unsigned char *pc = (unsigned char *)realeeprom;
    for (int i = 0; i < sizeof(EEPROMDATA); i++) {
        if (pb[i] != pc[i]) // Compare byte by byte.
        {
            WriteToSMBus(0x54, i, 1, pb[i]); // Physical EEPROM's content is different from what's held in memory.
        }
    }
}

/* The EepromCRC algorithm was obtained from the XKUtils 0.2 source released by
 * TeamAssembly under the GNU GPL.
 * Specifically, from XKCRC.cpp
 *
 * Rewritten to ANSI C by David Pye (dmp@davidmpye.dyndns.org)
 *
 * Thanks! */
void EepromCRC(unsigned char *crc, unsigned char *data, long dataLen) {
    unsigned char CRC_Data[0x5b + 4];
    int           pos = 0;
    memset(crc, 0x00, 4);

    memset(CRC_Data, 0x00, dataLen + 4);
    // Circle shift input data one byte right
    memcpy(CRC_Data + 0x01, data, dataLen - 1);
    memcpy(CRC_Data, data + dataLen - 1, 0x01);

    for (pos = 0; pos < 4; ++pos) {
        unsigned short CRCPosVal = 0xFFFF;
        unsigned long  l;
        for (l = pos; l < dataLen; l += 4) {
            CRCPosVal -= *(unsigned short *)(&CRC_Data[l]);
        }
        CRCPosVal &= 0xFF00;
        crc[pos] = (unsigned char)(CRCPosVal >> 8);
    }
}

void EepromSetVideoStandard(EEPROM_VideoStandard standard) {
    // Changing this setting requires that Checksum2
    // be recalculated.

    memcpy(eeprom.VideoStandard, &standard, 0x04);
    EepromCRC(eeprom.Checksum2, eeprom.SerialNumber, 0x28);
}

void EepromSetVideoFormat(EEPROM_VidScreenFormat format) {
    eeprom.VideoFlags[2] &= ~(EEPROM_VidScreenFullScreen | EEPROM_VidScreenWidescreen | EEPROM_VidScreenLetterbox);
    eeprom.VideoFlags[2] |= format;
    EepromCRC(eeprom.Checksum3, eeprom.TimeZoneBias, 0x5b);
}

void assertWriteEEPROM(void) {
    EEPROMDATA realeeprom;
    BootEepromReloadEEPROM(&realeeprom);
    BootEepromCompareAndWriteEEPROM(&realeeprom); // If there is at least one change that requires to write back to physical EEPROM. This function will write it.
}

int getGameRegionValue(EEPROMDATA *eepromPtr) {
    int           result = -1;
    unsigned char baEepromDataLocalCopy[0x30];
    int           version    = 0;
    unsigned int  gameRegion = 0;

    version                  = decryptEEPROMData((unsigned char *)eepromPtr, baEepromDataLocalCopy);

    if (version > EEPROM_EncryptV1_6) {
        result = EEPROM_XBERegionInvalid;
    } else {
        memcpy(&gameRegion, &baEepromDataLocalCopy[28 + 16], 4);
        if (gameRegion == EEPROM_XBERegionJapan) {
            result = EEPROM_XBERegionJapan;
        } else if (gameRegion == EEPROM_XBERegionEuropeAustralia) {
            result = EEPROM_XBERegionEuropeAustralia;
        } else if (gameRegion == EEPROM_XBERegionNorthAmerica) {
            result = EEPROM_XBERegionNorthAmerica;
        } else {
            result = EEPROM_XBERegionInvalid;
        }
    }
    return result;
}

int setGameRegionValue(unsigned char value) {
    unsigned char baEepromDataLocalCopy[0x30];
    int           version    = 0;
    unsigned int  gameRegion = value;

    version                  = decryptEEPROMData((unsigned char *)&eeprom, baEepromDataLocalCopy);

    // error, let's not do something stupid here. Leave with dignity.
    if (version > EEPROM_EncryptV1_6) {
        return -1;
    }

    // else we know the version
    memcpy(&baEepromDataLocalCopy[28 + 16], &gameRegion, 4);

    encryptEEPROMData(baEepromDataLocalCopy, &eeprom, version);

    // Everything went well, return new gameRegion.
    return gameRegion;
}

EEPROM_EncryptVersion EepromSanityCheck(EEPROMDATA *eepromPtr) {
    EEPROMDATA            decryptBuf;
    EEPROM_EncryptVersion version = decryptEEPROMData((unsigned char *)eepromPtr, (unsigned char *)&decryptBuf);
    debugSPIPrint(DEBUG_EEPROM_DRIVER, "Encrypt version = %u\n", version);
    if (version >= EEPROM_EncryptV1_0 && version <= EEPROM_EncryptV1_6) {
        unsigned int fourBytesParam = *(unsigned int *)(decryptBuf.XBERegion);
        debugSPIPrint(DEBUG_EEPROM_DRIVER, "XBE Region = %u\n", fourBytesParam);
        if (fourBytesParam != EEPROM_XBERegionEuropeAustralia &&
            fourBytesParam != EEPROM_XBERegionJapan &&
            fourBytesParam != EEPROM_XBERegionNorthAmerica) {
            return EEPROM_EncryptInvalid;
        }

        fourBytesParam = *(unsigned int *)(eepromPtr->VideoStandard);
        debugSPIPrint(DEBUG_EEPROM_DRIVER, "Video Standard = %08X\n", fourBytesParam);
        if (fourBytesParam != EEPROM_VideoStandardNTSC_J &&
            fourBytesParam != EEPROM_VideoStandardNTSC_M &&
            fourBytesParam != EEPROM_VideoStandardPAL_I) {
            return EEPROM_EncryptInvalid;
        }

        debugSPIPrint(DEBUG_EEPROM_DRIVER, "Video flags = %02X %02X %02X %02X\n", eepromPtr->VideoFlags[0],
                      eepromPtr->VideoFlags[1],
                      eepromPtr->VideoFlags[2],
                      eepromPtr->VideoFlags[3]);

        if (eepromPtr->VideoFlags[2] >= (EEPROM_VidResolutionEnable720p |
                                         EEPROM_VidResolutionEnable1080i |
                                         EEPROM_VidResolutionEnable480p |
                                         EEPROM_VidScreenFullScreen |
                                         EEPROM_VidScreenWidescreen |
                                         EEPROM_VidScreenLetterbox)) {
            return EEPROM_EncryptInvalid;
        }

        debugSPIPrint(DEBUG_EEPROM_DRIVER, "DVD playback zone = %02X %02X %02X %02X\n", eepromPtr->DVDPlaybackKitZone[0],
                      eepromPtr->DVDPlaybackKitZone[1],
                      eepromPtr->DVDPlaybackKitZone[2],
                      eepromPtr->DVDPlaybackKitZone[3]);
        if (eepromPtr->DVDPlaybackKitZone[1] != 0 || eepromPtr->DVDPlaybackKitZone[2] != 0 || eepromPtr->DVDPlaybackKitZone[3] != 0) {
            return EEPROM_EncryptInvalid;
        }

        if (eepromPtr->DVDPlaybackKitZone[0] > EEPROM_DVDRegionAirlines) {
            return EEPROM_EncryptInvalid;
        }

        return version;
    }

    return EEPROM_EncryptInvalid;
}

EEPROM_EncryptVersion decryptEEPROMData(unsigned char *eepromPtr, unsigned char *decryptedBuf) {
    struct rc4_key        RC4_key;
    EEPROM_EncryptVersion version = EEPROM_EncryptInvalid;
    EEPROM_EncryptVersion counter;
    unsigned char         baEepromDataLocalCopy[0x30];
    unsigned char         baKeyHash[20];
    unsigned char         baDataHashConfirm[20];

    // Static Version change not included yet

    for (counter = EEPROM_EncryptV1_0; counter <= EEPROM_EncryptV1_6; counter++) {
        memset(&RC4_key, 0, sizeof(rc4_key));
        memcpy(&baEepromDataLocalCopy[0], eepromPtr, 0x30);

        // Calculate the Key-Hash
        HMAC_hdd_calculation(counter, baKeyHash, &baEepromDataLocalCopy[0], 20, NULL);

        // initialize RC4 key
        rc4_prepare_key(baKeyHash, 20, &RC4_key);

        // decrypt data (from eeprom) with generated key
        rc4_crypt(&baEepromDataLocalCopy[20], 28, &RC4_key); // confounder, HDDkey and game region decryption in single block

        // Calculate the Confirm-Hash
        HMAC_hdd_calculation(counter, baDataHashConfirm, &baEepromDataLocalCopy[20], 8, &baEepromDataLocalCopy[28], 20, NULL);

        if (!memcmp(baEepromDataLocalCopy, baDataHashConfirm, 0x14)) {
            // Confirm Hash is correct
            // Copy actual Xbox Version to Return Value
            version = counter;
            // exits the loop
            break;
        }
    }

    // copy out decrypted Confounder, HDDKey and gameregion.
    if (decryptedBuf != NULL) {
        memcpy(decryptedBuf, baEepromDataLocalCopy, 0x30);
    }

    debugSPIPrint(DEBUG_EEPROM_DRIVER, "EEPROM decrypt %s!!   Version value : %u\n", counter > EEPROM_EncryptV1_6 ? "failure" : "success", version);

    return version;
}

void encryptEEPROMData(unsigned char decryptedInput[0x30], EEPROMDATA *targetEEPROMPtr, EEPROM_EncryptVersion targetVersion) {
    unsigned char  baKeyHash[20];
    unsigned char  baDataHashConfirm[20];
    struct rc4_key RC4_key;

    memset(&RC4_key, 0, sizeof(rc4_key));
    memset(baKeyHash, 0, 20);
    memset(baDataHashConfirm, 0, 20);

    // Calculate the Confirm-Hash
    HMAC_hdd_calculation(targetVersion, baDataHashConfirm, &decryptedInput[20], 8, &decryptedInput[28], 20, NULL);

    memcpy(decryptedInput, baDataHashConfirm, 20);

    // Calculate the Key-Hash
    HMAC_hdd_calculation(targetVersion, baKeyHash, &decryptedInput[0], 20, NULL);

    // initialize RC4 key
    rc4_prepare_key(baKeyHash, 20, &RC4_key);

    // decrypt data (from eeprom) with generated key
    rc4_crypt(&decryptedInput[20], 28, &RC4_key);

    // Save back to EEprom
    memcpy(targetEEPROMPtr, &decryptedInput[0], 0x30);
}

const EEPROMDATA *getRecoveryImage(void) {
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

// Without a list, the change is only counted
static unsigned char addChange(EEPROMChangeList *list, EEPROMModItem item, const char *origText, const char *newText) {
    if (list != NULL) {
        EEPROMChangeEntry_t *change = calloc(1, sizeof(EEPROMChangeEntry_t));
        change->eepromModItem       = item;
        change->label               = SettingChangeLabel[item];
        sprintf(change->changeString, "\"%s\" -> \"%s\"", origText, newText);
        putNewChangeInList(list, change);
    }
    return 1;
}

static void bytesToText(char *text, const unsigned char *bytes, int length, const char *separator) {
    for (int i = 0; i < length; i++) {
        text += sprintf(text, "%s%02X", i > 0 ? separator : "", bytes[i]);
    }
}

static unsigned char listEncryptedChanges(EEPROMChangeList *list) {
    unsigned char origHDDKey[16], HDDKey[16];
    unsigned char nbChanges      = 0;
    const int     origGameRegion = getGameRegionValue(&origEeprom);
    const int     gameRegion     = getGameRegionValue(&eeprom);

    BootHddKeyGenerateEepromKeyData((unsigned char *)&origEeprom, origHDDKey);
    BootHddKeyGenerateEepromKeyData((unsigned char *)&eeprom, HDDKey);

    if (memcmp(origHDDKey, HDDKey, sizeof(HDDKey)) != 0) {
        char origText[2 * sizeof(HDDKey) + 1], newText[2 * sizeof(HDDKey) + 1];
        bytesToText(origText, origHDDKey, sizeof(HDDKey), "");
        bytesToText(newText, HDDKey, sizeof(HDDKey), "");
        nbChanges += addChange(list, EEPROMModItem_HDDKkey, origText, newText);
    }

    if (origGameRegion != gameRegion) {
        nbChanges += addChange(list, EEPROMModItem_XBERegion, getGameRegionText(origGameRegion), getGameRegionText(gameRegion));
    }

    return nbChanges;
}

static unsigned char listChecksum2Changes(EEPROMChangeList *list) {
    unsigned char nbChanges = 0;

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

static unsigned char listChecksum3Changes(EEPROMChangeList *list) {
    static const struct {
        EEPROMModItem item;
        unsigned char flag;
    } resolutions[] = {
        { EEPROMModItem_VideoFlags_480p,  EEPROM_VidResolutionEnable480p},
        { EEPROMModItem_VideoFlags_720p,  EEPROM_VidResolutionEnable720p},
        {EEPROMModItem_VideoFlags_1080i, EEPROM_VidResolutionEnable1080i},
    };
    static const unsigned char resetChecksum[4] = {0xFF, 0xFF, 0xFF, 0xFF};
    const unsigned char        origFlags        = origEeprom.VideoFlags[2];
    const unsigned char        newFlags         = eeprom.VideoFlags[2];
    const unsigned char        changedFlags     = origFlags ^ newFlags;
    unsigned char              nbChanges        = 0;

    if (memcmp(eeprom.Checksum3, resetChecksum, sizeof(resetChecksum)) == 0) {
        return addChange(list, EEPROMModItem_UserSettings, "Saved", "Reset");
    }

    if (changedFlags & (EEPROM_VidScreenWidescreen | EEPROM_VidScreenLetterbox)) {
        nbChanges += addChange(list, EEPROMModItem_VideoFlags_Format, getScreenFormatText(origFlags), getScreenFormatText(newFlags));
    }

    for (int i = 0; i < sizeof(resolutions) / sizeof(resolutions[0]); i++) {
        const unsigned char flag = resolutions[i].flag;
        if (changedFlags & flag) {
            nbChanges += addChange(list, resolutions[i].item, (origFlags & flag) ? "Yes" : "No", (newFlags & flag) ? "Yes" : "No");
        }
    }

    if (origEeprom.DVDPlaybackKitZone[0] != eeprom.DVDPlaybackKitZone[0]) {
        nbChanges += addChange(list, EEPROMModItem_DVDPlaybackKitZone, getDVDRegionText(origEeprom.DVDPlaybackKitZone[0]), getDVDRegionText(eeprom.DVDPlaybackKitZone[0]));
    }

    return nbChanges;
}

unsigned char generateEEPROMChangeList(bool genStrings, EEPROMChangeList *out) {
    EEPROMChangeList *list      = genStrings ? out : NULL;
    unsigned char     nbChanges = 0;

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

void cleanEEPROMSettingsChangeListStruct(EEPROMChangeList *input) {
    EEPROMChangeEntry_t *nextEntry;
    EEPROMChangeEntry_t *curEntry = input->firstChangeEntry;

    while (curEntry != NULL) {
        nextEntry = curEntry->nextChange;
        free(curEntry);
        curEntry = nextEntry;
    }

    input->changeCount      = 0;
    input->firstChangeEntry = NULL;
}

// Offset is from the start of the EEPROM
static void revertEncryptedField(const unsigned int offset, const unsigned int length) {
    unsigned char               current[0x30], original[0x30];
    const EEPROM_EncryptVersion version = decryptEEPROMData((unsigned char *)&eeprom, current);

    if (version == EEPROM_EncryptInvalid || decryptEEPROMData((unsigned char *)&origEeprom, original) == EEPROM_EncryptInvalid) {
        memcpy(&eeprom, &origEeprom, sizeof(current)); // Fields can't be separated
        return;
    }

    memcpy(&current[offset], &original[offset], length);
    encryptEEPROMData(current, &eeprom, version);
}

static void revertVideoFlags(const unsigned char mask) {
    eeprom.VideoFlags[2] = (eeprom.VideoFlags[2] & ~mask) | (origEeprom.VideoFlags[2] & mask);
}

// Go back to the value read at boot
void revertEEPROMItem(EEPROMModItem item) {
    switch (item) {
    case EEPROMModItem_HDDKkey:
        revertEncryptedField(offsetof(EEPROMDATA, HDDKkey), sizeof(eeprom.HDDKkey));
        return;
    case EEPROMModItem_XBERegion:
        revertEncryptedField(offsetof(EEPROMDATA, XBERegion), sizeof(eeprom.XBERegion));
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
        memcpy(eeprom.Checksum3, origEeprom.Checksum3, 4);
        memcpy(eeprom.TimeZoneBias, origEeprom.TimeZoneBias, 0x5b);
        return;
    default:
        return;
    }

    if (item < EEPROMModItem_VideoFlags_Format) {
        EepromCRC(eeprom.Checksum2, eeprom.SerialNumber, 0x28);
    } else {
        EepromCRC(eeprom.Checksum3, eeprom.TimeZoneBias, 0x5b);
    }
}

static void putNewChangeInList(EEPROMChangeList *list, EEPROMChangeEntry_t *change) {
    EEPROMChangeEntry_t *cycler = list->firstChangeEntry;

    list->changeCount += 1;
    if (list->firstChangeEntry == NULL) {
        list->firstChangeEntry = change;
        return;
    }

    while (cycler->nextChange != NULL) {
        cycler = cycler->nextChange;
    }

    cycler->nextChange = change;
}

const char *getGameRegionText(EEPROM_XBERegion gameRegion) {
    // The value may come straight from a blank or corrupt EEPROM
    if ((unsigned int)gameRegion >= sizeof(Gameregiontext) / sizeof(Gameregiontext[0])) {
        return Gameregiontext[EEPROM_XBERegionInvalid];
    }
    return Gameregiontext[gameRegion];
}

const char *getDVDRegionText(EEPROM_DVDRegion dvdRegion) {
    if ((unsigned int)dvdRegion >= sizeof(DVDregiontext) / sizeof(DVDregiontext[0])) {
        return "Unknown";
    }
    return DVDregiontext[dvdRegion];
}

const char *getVideoStandardText(EEPROM_VideoStandard vidStandard) {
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
const char *getScreenFormatText(EEPROM_VidScreenFormat vidFormat) {
    if (vidFormat & EEPROM_VidScreenWidescreen) {
        return Vidformattext[1];
    }
    if (vidFormat & EEPROM_VidScreenLetterbox) {
        return Vidformattext[2];
    }
    return Vidformattext[0];
}
