// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * Parts are from the Team-Assembly XKUtils thx.
 *
 */

#ifndef _BootEEPROM_H_
#define _BootEEPROM_H_

#include <stdbool.h>
#include <stdint.h>

// EEPROM Data struct value enum
typedef enum {
    EEPROM_DVDRegion0        = 0x00, // Region Clear
    EEPROM_DVDRegion1        = 0x01, // USA
    EEPROM_DVDRegion2        = 0x02, // Europe
    EEPROM_DVDRegion3        = 0x03, // India
    EEPROM_DVDRegion4        = 0x04, // Australia
    EEPROM_DVDRegion5        = 0x05, // USSR
    EEPROM_DVDRegion6        = 0x06, // China
    EEPROM_DVDRegionFree     = 0x07, // Free
    EEPROM_DVDRegionAirlines = 0x08  // Airlines
} EEPROM_DVDRegion;

typedef enum {
    EEPROM_VideoStandardInvalid = 0x00000000,
    EEPROM_VideoStandardNTSC_M  = 0x00400100,
    EEPROM_VideoStandardNTSC_J  = 0x00400200,
    EEPROM_VideoStandardPAL_I   = 0x00800300
} EEPROM_VideoStandard;

typedef enum {
    EEPROM_XBERegionInvalid         = 0x00,
    EEPROM_XBERegionNorthAmerica    = 0x01,
    EEPROM_XBERegionJapan           = 0x02,
    EEPROM_XBERegionEuropeAustralia = 0x04
} EEPROM_XBERegion;

typedef enum {
    EEPROM_VidScreenFullScreen = 0x00,
    EEPROM_VidScreenWidescreen = 0x01,
    EEPROM_VidScreenLetterbox  = 0x10
} EEPROM_VidScreenFormat;

typedef enum {
    EEPROM_VidResolutionEnable720p  = 0x02,
    EEPROM_VidResolutionEnable1080i = 0x04,
    EEPROM_VidResolutionEnable480p  = 0x08
} EEPROM_VidResolutionEnable;

typedef enum {
    EEPROM_EncryptInvalid = 0x00,
    EEPROM_EncryptV1_0    = 0x0A,
    EEPROM_EncryptV1_1    = 0x0B,
    EEPROM_EncryptV1_6    = 0x0C
} EEPROM_EncryptVersion;

// Structure that holds contents of 256 byte EEPROM image..
typedef struct {
    uint8_t HMAC_SHA1_Hash[20]; // 0x00 - 0x13 HMAC_SHA1 Hash
    uint8_t Confounder[8];      // 0x14 - 0x1B RC4 Encrypted Confounder ??
    uint8_t HDDKkey[16];        // 0x1C - 0x2B RC4 Encrypted HDD key
    uint8_t XBERegion[4];       // 0x2C - 0x2F RC4 Encrypted Region code (0x01 North America, 0x02 Japan, 0x04 Europe)

    uint8_t Checksum2[4];     // 0x30 - 0x33 Checksum of next 44 bytes
    uint8_t SerialNumber[12]; // 0x34 - 0x3F Xbox serial number
    uint8_t MACAddress[6];    // 0x40 - 0x45 Ethernet MAC address
    uint8_t UNKNOWN2[2];      // 0x46 - 0x47  Unknown Padding ?

    uint8_t OnlineKey[16]; // 0x48 - 0x57 Online Key ?

    uint8_t VideoStandard[4]; // 0x58 - 0x5B  ** 0x00014000 = NTSC, 0x00038000 = PAL, 0x00400100 = EEPROM_VideoStandardNTSC_J

    uint8_t UNKNOWN3[4]; // 0x5C - 0x5F  Unknown Padding ?

    // Comes configured up to here from factory..  everything after this can be zero'd out...
    // To reset XBOX to Factory settings, Make checksum3 0xFFFFFFFF and zero all data below (0x64-0xFF)
    // Doing this will Reset XBOX and upon startup will get Language & Setup screen...
    uint8_t Checksum3[4]; // 0x60 - 0x63  other Checksum of next

    uint8_t TimeZoneBias[4];    // 0x64 - 0x67 Zone Bias?
    uint8_t TimeZoneStdName[4]; // 0x68 - 0x6B Standard timezone
    uint8_t TimeZoneDltName[4]; // 0x5C - 0x6F Daylight timezone
    uint8_t UNKNOWN4[8];        // 0x70 - 0x77 Unknown Padding ?
    uint8_t TimeZoneStdDate[4]; // 0x78 - 0x7B 10-05-00-02 (Month-Day-DayOfWeek-Hour)
    uint8_t TimeZoneDltDate[4]; // 0x7C - 0x7F 04-01-00-02 (Month-Day-DayOfWeek-Hour)
    uint8_t UNKNOWN5[8];        // 0x80 - 0x87 Unknown Padding ?
    uint8_t TimeZoneStdBias[4]; // 0x88 - 0x8B Standard Bias?
    uint8_t TimeZoneDltBias[4]; // 0x8C - 0x8F Daylight Bias?

    uint8_t LanguageID[4]; // 0x90 - 0x93 Language ID

    uint8_t VideoFlags[4]; // 0x94 - 0x97 Video Settings - 0x96 b0==widescreen 0x96 b4 == letterbox
    uint8_t AudioFlags[4]; // 0x98 - 0x9B Audio Settings

    uint8_t ParentalControlGames[4];  // 0x9C - 0x9F 0=MAX rating
    uint8_t ParentalControlPwd[4];    // 0xA0 - 0xA3 7=X, 8=Y, B=LTrigger, C=RTrigger
    uint8_t ParentalControlMovies[4]; // 0xA4 - 0xA7 0=Max rating

    uint8_t XBOXLiveIPAddress[4];  // 0xA8 - 0xAB XBOX Live IP Address..
    uint8_t XBOXLiveDNS[4];        // 0xAC - 0xAF XBOX Live DNS Server..
    uint8_t XBOXLiveGateWay[4];    // 0xB0 - 0xB3 XBOX Live Gateway Address..
    uint8_t XBOXLiveSubNetMask[4]; // 0xB4 - 0xB7 XBOX Live Subnet Mask..
    uint8_t OtherSettings[4];      // 0xA8 - 0xBB Other XBLive settings ?

    uint8_t DVDPlaybackKitZone[4]; // 0xBC - 0xBF DVD Playback Kit Zone

    uint8_t MemoryTiming[64]; // 0xC0 - 0xFF Memory timing data for 1.6
} __attribute__((packed)) EEPROMDATA;

// The first part of the EEPROM (0x00 - 0x2F), once decrypted
typedef struct {
    uint8_t  hash[20];
    uint8_t  confounder[8];
    uint8_t  HDDKey[16];
    uint32_t gameRegion; // EEPROM_XBERegion
} __attribute__((packed)) DecryptedEEPROM;

extern EEPROMDATA         eeprom;
extern EEPROMDATA         origEeprom; // Populated at boot and nowhere else.
extern EEPROMDATA*        editeeprom;

typedef enum {
    EEPROMModItem_HDDKkey = 0,
    EEPROMModItem_XBERegion,
    // Below is checksum2
    EEPROMModItem_SerialNumber,
    EEPROMModItem_MACAddress,
    EEPROMModItem_VideoStandard,
    // Below is checksum3
    EEPROMModItem_VideoFlags_Format,
    EEPROMModItem_VideoFlags_480p,
    EEPROMModItem_VideoFlags_720p,
    EEPROMModItem_VideoFlags_1080i,
    EEPROMModItem_DVDPlaybackKitZone,
    EEPROMModItem_UserSettings, // All of the checksum3 section was reset
    // Helper
    EEPROMModItem_Count
} EEPROMModItem;

typedef struct EEPROMChangeEntry {
    const char*               label;
    char                      changeString[35 + 35 + 3];
    struct EEPROMChangeEntry* nextChange;
    EEPROMModItem             eepromModItem;
} EEPROMChangeEntry_t;

typedef struct
{
    EEPROMChangeEntry_t* firstChangeEntry;
} EEPROMChangeList;

extern EEPROMChangeList eepromChangeList;

void                    BootEepromReadEntireEEPROM(void);
void                    eepromChangeTrackerInit(void);
// To call after a change
void                    updateFactoryChecksum(EEPROMDATA* eepromPtr); // Serial number, MAC address, online key and video standard
void                    updateUserChecksum(EEPROMDATA* eepromPtr);    // Everything from the time zone to the DVD region
void                    EepromSetVideoStandard(EEPROM_VideoStandard standard);
void                    EepromSetVideoFormat(EEPROM_VidScreenFormat format);
// Like after leaving the factory. The Xbox asks for the language and the time again.
void                    EepromResetUserSettings(void);
// Both return EEPROM_EncryptInvalid if it can't be decrypted. The sanity check also looks at some of the values.
EEPROM_EncryptVersion   EepromSanityCheck(const EEPROMDATA* eepromPtr);
EEPROM_EncryptVersion   decryptEEPROMData(const EEPROMDATA* eepromPtr, DecryptedEEPROM* decrypted); // decrypted can be NULL
void                    encryptEEPROMData(const DecryptedEEPROM* decrypted, EEPROMDATA* eepromPtr, EEPROM_EncryptVersion version);
const EEPROMDATA*       getRecoveryImage(void);
// Returns how many values are different from the ones read at boot, and adds them to the list if it isn't NULL
uint8_t                 listEEPROMChanges(EEPROMChangeList* list);
void                    cleanEEPROMSettingsChangeListStruct(EEPROMChangeList* input);
void                    revertEEPROMItem(EEPROMModItem item);

// Writes what was changed since boot to the chip
void                    assertWriteEEPROM(void);
EEPROM_XBERegion        getGameRegionValue(const EEPROMDATA* eepromPtr);
bool                    setGameRegionValue(EEPROM_XBERegion region);

const char*             getGameRegionText(EEPROM_XBERegion gameRegion);
const char*             getDVDRegionText(EEPROM_DVDRegion dvdRegion);
const char*             getVideoStandardText(EEPROM_VideoStandard vidStandard);
const char*             getScreenFormatText(EEPROM_VidScreenFormat vidFormat);
#endif // _BootEEPROM_H_
