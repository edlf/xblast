// SPDX-License-Identifier: GPL-2.0-or-later

/* Cromwell IDE driver code - GNU GPL */

#ifndef __BOOTIDE_H__
#define __BOOTIDE_H__

#include <stdbool.h>
#include <stdint.h>

// What is known about a drive after BootIdeInit()
typedef struct {
    bool     exists;
    bool     isAtapi; // A DVD drive, not a hard drive

    uint8_t  model[40 + 1];
    uint8_t  serial[20 + 1];
    uint8_t  firmware[8 + 1];
    uint8_t  modelLength;
    uint8_t  serialLength;

    uint64_t sectorCount;        // The whole drive
    uint32_t logicalSectorSize;  // In bytes
    uint32_t physicalSectorSize; // In bytes
    uint8_t  sectorsPerBlock;    // For WRITE MULTIPLE. 0 if the drive can't do it.

    bool     hasLBA; // Very old drives need the cylinder, head and sector instead
    uint16_t cylinders;
    uint16_t heads;
    uint16_t sectorsPerTrack;

    uint8_t  cableConductors; // 40, 80 or 0 if unknown. Same for both drives, they share the cable
    bool     isSATA;          // true if it's a SATA drive behind an adapter
    uint16_t udmaModes;       // Bit 0 for UDMA0, bit 1 for UDMA1...

    bool     isFATX;
    bool     hasPartitionTable;

    uint16_t securityState; // See DRIVE_SECURITY_...
    uint16_t masterPasswordId;

    bool     hasSMART;
    bool     isSMARTEnabled;
} DriveInfo;

extern DriveInfo driveInfo[]; // Master and slave

// securityState
#define DRIVE_SECURITY_SUPPORTED  0x0001
#define DRIVE_SECURITY_ENABLED    0x0002 // It has a password, and locks itself when the power goes off
#define DRIVE_SECURITY_LOCKED     0x0004 // Can't be read or written until it gets the password
#define DRIVE_SECURITY_LOCKED_OUT 0x0010 // Too many wrong passwords, it needs a power off to accept another one

static inline bool isHardDrive(const int driveId) {
    return driveInfo[driveId].exists && driveInfo[driveId].isAtapi == false;
}

static inline bool hasDriveSecurity(const int driveId) {
    return driveInfo[driveId].securityState & DRIVE_SECURITY_SUPPORTED;
}

// What the menus call a locked drive. It can still be readable, see isDriveLocked()
static inline bool hasDrivePassword(const int driveId) {
    return driveInfo[driveId].securityState & DRIVE_SECURITY_ENABLED;
}

static inline bool isDriveLocked(const int driveId) {
    return driveInfo[driveId].securityState & DRIVE_SECURITY_LOCKED;
}

static inline bool isDriveLockedOut(const int driveId) {
    return driveInfo[driveId].securityState & DRIVE_SECURITY_LOCKED_OUT;
}

typedef enum {
    IDE_CMD_READ                  = 0x20,
    IDE_CMD_READ_EXT              = 0x24, // The EXT ones have a 48 bits sector number
    IDE_CMD_WRITE                 = 0x30,
    IDE_CMD_WRITE_EXT             = 0x34,
    IDE_CMD_WRITE_MULTIPLE        = 0xC5,
    IDE_CMD_WRITE_MULTIPLE_EXT    = 0x39,
    IDE_CMD_SET_MULTIPLE_MODE     = 0xC6,
    IDE_CMD_CACHE_FLUSH           = 0xE7,
    IDE_CMD_CACHE_FLUSH_EXT       = 0xEA,
    IDE_CMD_STANDBY_IMMEDIATE     = 0xE0,

    IDE_CMD_IDENTIFY              = 0xEC,
    IDE_CMD_SET_FEATURES          = 0xEF,
    IDE_CMD_SMART                 = 0xB0,

    IDE_CMD_ATAPI_PACKET          = 0xA0,
    IDE_CMD_PACKET_IDENTIFY       = 0xA1,

    IDE_CMD_SECURITY_SET_PASSWORD = 0xF1,
    IDE_CMD_SECURITY_UNLOCK       = 0xF2,
    IDE_CMD_SECURITY_DISABLE      = 0xF6
} ide_command_t;

// For IDE_CMD_SMART
typedef enum {
    SMART_READ_VALUES     = 0xD0,
    SMART_READ_THRESHOLDS = 0xD1,
    SMART_ENABLE          = 0xD8,
    SMART_DISABLE         = 0xD9,
    SMART_RETURN_STATUS   = 0xDA
} SMARTCommand;

#define DRIVE_PASSWORD_LENGTH 20

void BootIdeInit(void);

// These return 0 if it worked

// size is 512 bytes or less for a hard drive, starting at offset. It's 2048 for a DVD drive, without offset.
int  BootIdeReadSector(const int driveId, void* buffer, const uint64_t sector, int offset, int size);
// tries is how many times a sector is sent if the drive can't write it. 0 is the same as 1.
int  BootIdeWriteSector(const int driveId, const void* buffer, const uint64_t sector, uint8_t tries);
// Up to 256 sectors, 0 is the same as 256. Faster than one by one.
int  BootIdeWriteMultiple(const int driveId, const void* buffer, const uint64_t sector, uint16_t count, uint8_t tries);
int  BootIdeFlushCache(const int driveId);

// key gets DRIVE_PASSWORD_LENGTH bytes
int  CalculateDrivePassword(const int driveId, uint8_t* key, uint8_t* eepromPtr);
// The drive locks itself with that password from the next power off on. The master password becomes TEAMASSEMBLY.
int  BootIdeSetPassword(const int driveId, const uint8_t* password);
// To unlock the drive until the next power off, or to remove its password: IDE_CMD_SECURITY_UNLOCK or _DISABLE.
// A master password is a text. The other one has DRIVE_PASSWORD_LENGTH bytes.
int  BootIdeSendPassword(const int driveId, const ide_command_t command, const void* password, const bool isMaster);

// Only for right before the power is cut
void BootIdeStandby(void);

// These return true if it worked
bool driveSetSMART(const int driveId, const bool isEnabled);
bool driveSMARTReadData(const int driveId, const SMARTCommand command, uint8_t* buffer); // 512 bytes

// 0 if the drive is fine, 1 if it's about to fail, -1 if it can't tell.
int  driveGetSMARTStatus(const int driveId);

#endif
