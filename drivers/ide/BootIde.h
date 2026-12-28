/* Cromwell IDE driver code - GNU GPL */

/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#ifndef __BOOTIDE_H__
#define __BOOTIDE_H__

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    EDT_UNKNOWN = 0,
    EDT_XBOXFS
} enumDriveType;

typedef struct tsHarddiskInfo { // this is the retained knowledge about an IDE device after init
    unsigned short m_fwPortBase;
    unsigned short m_wCountHeads;
    unsigned short m_wCountCylinders;
    unsigned short m_wCountSectorsPerTrack;
    uint64_t       m_dwCountSectorsTotal;  /* total */
    unsigned int   m_dwLogicalSectorSize;  // In bytes
    unsigned int   m_dwPhysicalSectorSize; // In bytes
    unsigned char  m_bLbaMode;             /* am i lba (0x40) or chs (0x00) */
    unsigned char  m_szIdentityModelNumber[40];
    unsigned char  term_space_1[2];
    unsigned char  m_szSerial[20];
    unsigned char  term_space_2[2];
    unsigned char  m_szFirmware[8];
    unsigned char  term_space_3[2];
    unsigned char  m_fDriveExists;
    unsigned char  m_fAtapi; // true if a CDROM, etc
    enumDriveType  m_enumDriveType;
    unsigned char  m_bCableConductors; // 40, 80 or 0 if unknown. Same for both devices, they share the cable
    bool           m_fSATA;            // true if it's a SATA drive behind an adapter
    unsigned short m_wAtaRevisionSupported;
    unsigned char  s_length;
    unsigned char  m_length;
    char           m_fHasPartitionTable : 2;
    unsigned short m_securitySettings; // This contains the contents of the ATA security regs
    unsigned short m_masterPassSupport;
    unsigned char  m_maxBlockTransfer; // Max number of blocks allowed in a single transfer.
    bool           m_fHasSMARTcapabilities;
    bool           m_fSMARTEnabled;
    unsigned char  m_SMARTFeaturesSupported;
} tsHarddiskInfo;

extern tsHarddiskInfo tsaHarddiskInfo[]; // static struct stores data about attached drives

typedef enum {
    IDE_CMD_READ_MULTI_RETRY      = 0x20,

    IDE_CMD_READ_EXT              = 0x24, /* 48-bit LBA */
    IDE_CMD_WRITE_MULTI_RETRY     = 0x30,
    IDE_CMD_WRITE_EXT             = 0x34,
    IDE_CMD_WRITE_MULTIPLE_EXT    = 0x39,

    IDE_CMD_SMART                 = 0xB0,
    IDE_CMD_WRITE_MULTIPLE        = 0xC5,
    IDE_CMD_SET_MULTIPLE_MODE     = 0xC6,
    IDE_CMD_CACHE_FLUSH           = 0xE7,
    IDE_CMD_CACHE_FLUSH_EXT       = 0xEA,

    // Get info commands
    IDE_CMD_IDENTIFY              = 0xEC,
    IDE_CMD_PACKET_IDENTIFY       = 0xA1,

    IDE_CMD_SET_FEATURES          = 0xEF,

    IDE_CMD_ATAPI_PACKET          = 0xA0,

    // IDE security commands
    IDE_CMD_SECURITY_SET_PASSWORD = 0xF1,
    IDE_CMD_SECURITY_UNLOCK       = 0xF2,
    IDE_CMD_SECURITY_DISABLE      = 0xF6
} ide_command_t;

// Methods
int  BootIdeInit(void);

int  DriveSecurityChange(unsigned uIoBase, const int driveId, ide_command_t ide_cmd, unsigned char *password);
int  CalculateDrivePassword(const int driveId, unsigned char *key, unsigned char *eepromPtr);

int  BootIdeReadSector(const int nDriveIndex, void *pbBuffer, const uint64_t block, int byte_offset, int n_bytes);

int  BootIdeWriteSector(const int nDriveIndex, const void *pbBuffer, const uint64_t block, unsigned char retry);
int  BootIdeWriteMultiple(const int nDriveIndex, const void *pbBuffer, const uint64_t startLBA, unsigned short len, unsigned char retry);
int  BootIdeFlushCache(const int nDriveIndex);

bool driveToggleSMARTFeature(const int nDriveIndex, unsigned short smart_cmd);
int  driveSMARTRETURNSTATUS(const int nDriveIndex);
bool driveSMARTReadData(const int nDriveIndex, const unsigned char smart_cmd, unsigned char *buffer);

int  HDD_SECURITY_SendATACommand(const int nIndexDrive, ide_command_t ATACommand, char *password, bool masterPassword);

#endif
