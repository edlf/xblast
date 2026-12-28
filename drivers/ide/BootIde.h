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
    uint16_t      m_fwPortBase;
    uint16_t      m_wCountHeads;
    uint16_t      m_wCountCylinders;
    uint16_t      m_wCountSectorsPerTrack;
    uint64_t      m_dwCountSectorsTotal;  /* total */
    uint32_t      m_dwLogicalSectorSize;  // In bytes
    uint32_t      m_dwPhysicalSectorSize; // In bytes
    uint8_t       m_bLbaMode;             /* am i lba (0x40) or chs (0x00) */
    uint8_t       m_szIdentityModelNumber[40];
    uint8_t       term_space_1[2];
    uint8_t       m_szSerial[20];
    uint8_t       term_space_2[2];
    uint8_t       m_szFirmware[8];
    uint8_t       term_space_3[2];
    uint8_t       m_fDriveExists;
    uint8_t       m_fAtapi; // true if a CDROM, etc
    enumDriveType m_enumDriveType;
    uint8_t       m_bCableConductors; // 40, 80 or 0 if unknown. Same for both devices, they share the cable
    bool          m_fSATA;            // true if it's a SATA drive behind an adapter
    uint16_t      m_wAtaRevisionSupported;
    uint8_t       s_length;
    uint8_t       m_length;
    char          m_fHasPartitionTable : 2;
    uint16_t      m_securitySettings; // This contains the contents of the ATA security regs
    uint16_t      m_masterPassSupport;
    uint8_t       m_maxBlockTransfer; // Max number of blocks allowed in a single transfer.
    bool          m_fHasSMARTcapabilities;
    bool          m_fSMARTEnabled;
    uint8_t       m_SMARTFeaturesSupported;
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
    IDE_CMD_STANDBY_IMMEDIATE     = 0xE0,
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

int  DriveSecurityChange(uint32_t uIoBase, const int driveId, ide_command_t ide_cmd, uint8_t *password);
int  CalculateDrivePassword(const int driveId, uint8_t *key, uint8_t *eepromPtr);

int  BootIdeReadSector(const int nDriveIndex, void *pbBuffer, const uint64_t block, int byte_offset, int n_bytes);

int  BootIdeWriteSector(const int nDriveIndex, const void *pbBuffer, const uint64_t block, uint8_t retry);
int  BootIdeWriteMultiple(const int nDriveIndex, const void *pbBuffer, const uint64_t startLBA, uint16_t len, uint8_t retry);
int  BootIdeFlushCache(const int nDriveIndex);
void BootIdeStandby(void);

bool driveToggleSMARTFeature(const int nDriveIndex, uint16_t smart_cmd);
int  driveSMARTRETURNSTATUS(const int nDriveIndex);
bool driveSMARTReadData(const int nDriveIndex, const uint8_t smart_cmd, uint8_t *buffer);

int  HDD_SECURITY_SendATACommand(const int nIndexDrive, ide_command_t ATACommand, char *password, bool masterPassword);

#endif
