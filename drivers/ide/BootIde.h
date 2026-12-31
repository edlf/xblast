// SPDX-License-Identifier: GPL-2.0-or-later

/* Cromwell IDE driver code - GNU GPL */

#ifndef __BOOTIDE_H__
#define __BOOTIDE_H__

#include "xblast/settings/xblastSettingsDefs.h"
#include <stdbool.h>
#include <stdint.h>

// The other registers are in BootIde.c. The interrupt handler needs this one.
#define IDE_BASE       0x1F0
#define IDE_REG_STATUS (IDE_BASE + 7) // When read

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
    bool     isUDMAEnabled;   // Done before the first UDMA transfer
    uint8_t  udmaFailures;    // In a row, that then worked with PIO. See usesUDMA()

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

// The fastest mode for a cable with 40 conductors. BootPciPeripheralInitialization() sets the controller to it.
#define UDMA_MODE         2
#define MAX_UDMA_MODE     5 // Of the controller. More than UDMA2 needs a cable with 80 conductors.
#define MAX_UDMA_FAILURES 3

// The Xbox always uses UDMA2. PIO is only for drives that can't do it, if the user turns UDMA off, or if it fails several times.
static inline bool usesUDMA(const int driveId) {
    const DriveInfo* info = &driveInfo[driveId];

    if (xblastSettings.OSsettings.useUDMA == 0) {
        return false;
    }
    return isHardDrive(driveId) && info->hasLBA && (info->udmaModes & (1 << UDMA_MODE)) && info->udmaFailures < MAX_UDMA_FAILURES;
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
    IDE_CMD_READ_DMA              = 0xC8,
    IDE_CMD_READ_DMA_EXT          = 0x25,
    IDE_CMD_WRITE                 = 0x30,
    IDE_CMD_WRITE_EXT             = 0x34,
    IDE_CMD_WRITE_DMA             = 0xCA,
    IDE_CMD_WRITE_DMA_EXT         = 0x35,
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

// The first sector that needs the commands with 48 bits. The number itself still fits in 28 bits, but a drive has up to
// 0x0FFFFFFF sectors without them, so the last one is 0x0FFFFFFE.
#define IDE_LBA48_START 0x0FFFFFFF

// All of these can be used in a thread. The main loop goes on while the drive is busy, see threads.h.

void BootIdeInit(void);

// These return 0 if it worked

// size is 512 bytes or less for a hard drive, starting at offset. It's 2048 for a DVD drive, without offset.
int  BootIdeReadSector(const int driveId, void* buffer, const uint64_t sector, int offset, int size);
// Same, always with PIO
int  BootIdeReadSectorPIO(const int driveId, void* buffer, const uint64_t sector, int offset, int size);
// Only for hard drives, any number of sectors. A lot faster than one by one. Says which sector can't be read.
int  BootIdeReadMultiple(const int driveId, void* buffer, const uint64_t sector, const uint32_t count);
// For the speed test. Everything uses this mode after that, so it has to be set back to UDMA_MODE. Returns false if the drive can't do it.
bool BootIdeSetUDMAMode(const int driveId, const int mode);
// For the speed test, without PIO if it fails. Up to 256 sectors, to an address that is a multiple of 4.
int  BootIdeReadUDMA(const int driveId, void* buffer, const uint64_t sector, const uint32_t count);
// Same. If it fails, some of the sectors may be written.
int  BootIdeWriteUDMA(const int driveId, const void* buffer, const uint64_t sector, const uint32_t count);
// tries is how many times a sector is sent if the drive can't write it. 0 is the same as 1.
int  BootIdeWriteSector(const int driveId, const void* buffer, const uint64_t sector, uint8_t tries);
// Up to 256 sectors, 0 is the same as 256. Faster than one by one.
int  BootIdeWriteMultiple(const int driveId, const void* buffer, const uint64_t sector, uint16_t count, uint8_t tries);
// Same, always with PIO
int  BootIdeWriteMultiplePIO(const int driveId, const void* buffer, const uint64_t sector, uint16_t count, uint8_t tries);
int  BootIdeFlushCache(const int driveId);

// password gets DRIVE_PASSWORD_LENGTH bytes. Returns false if the EEPROM is damaged.
bool CalculateDrivePassword(const int driveId, uint8_t* password, const EEPROMDATA* source);
// The drive locks itself with that password from the next power off on. The master password becomes TEAMASSEMBLY.
int  BootIdeSetPassword(const int driveId, const uint8_t* password);
// To unlock the drive until the next power off, or to remove its password: IDE_CMD_SECURITY_UNLOCK or _DISABLE.
// A master password is a text. The other one has DRIVE_PASSWORD_LENGTH bytes.
int  BootIdeSendPassword(const int driveId, const ide_command_t command, const void* password, const bool isMaster);

// For a drive locked with a key that isn't in the EEPROM. Reads the password from the drive itself
// with vendor-specific commands (Western Digital and two Seagate models), then unlocks and removes
// it. Returns true if the drive is now unlocked. BootIdeCanVendorUnlock() says if the model is one
// that can be tried at all.
bool BootIdeCanVendorUnlock(const int driveId);
bool BootIdeVendorUnlock(const int driveId);

// Only for right before the power is cut
void BootIdeStandby(void);

// These return true if it worked
bool driveSetSMART(const int driveId, const bool isEnabled);
bool driveSMARTReadData(const int driveId, const SMARTCommand command, uint8_t* buffer); // 512 bytes

// 0 if the drive is fine, 1 if it's about to fail, -1 if it can't tell.
int  driveGetSMARTStatus(const int driveId);

#endif
