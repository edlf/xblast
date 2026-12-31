// SPDX-License-Identifier: GPL-2.0-only

/*
 *  This code was originally from:
 *   UBL, The Universal Talkware Boot Loader
 *    Copyright (C) 2000 Universal Talkware Inc.
 */

#include "BootIde.h"
#include "BootEEPROM.h"
#include "BootFATX.h"
#include "BootHddKey.h"
#include "BootVideo.h"
#include "ioports.h"
#include "lib/misc/print.h"
#include "lib/misc/threads.h"
#include "lib/time/timeManagement.h"
#include "pci.h"
#include "string.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/modchip/ModchipControl.h"

#define IDE_SECTOR_SIZE   512
#define ATAPI_SECTOR_SIZE 2048
#define ATAPI_PACKET_SIZE 12

// The registers. The master and the slave share them, IDE_REG_DEVICE says which one has to listen.
// IDE_BASE and IDE_REG_STATUS are in BootIde.h.
#define IDE_REG_DATA     (IDE_BASE + 0) // Word
#define IDE_REG_ERROR    (IDE_BASE + 1) // When read
#define IDE_REG_FEATURE  (IDE_BASE + 1) // When written
#define IDE_REG_COUNT    (IDE_BASE + 2)
#define IDE_REG_LBA_LOW  (IDE_BASE + 3)
#define IDE_REG_LBA_MID  (IDE_BASE + 4)
#define IDE_REG_LBA_HIGH (IDE_BASE + 5)
#define IDE_REG_DEVICE   (IDE_BASE + 6)
#define IDE_REG_COMMAND  (IDE_BASE + 7)     // When written
#define IDE_REG_CONTROL  (IDE_BASE + 0x206) // When written
#define IDE_REG_STATUS_2 (IDE_BASE + 0x206) // When read. Same as IDE_REG_STATUS, can be read during a DMA transfer

// The bus master is the part of the controller that does the DMA transfers: from the drive to the RAM without the CPU
#define IDE_BUS_MASTER_COMMAND 0xFF60
#define IDE_BUS_MASTER_STATUS  0xFF62
#define IDE_BUS_MASTER_TABLE   0xFF64 // Address of dmaTable

// IDE_REG_STATUS
#define IDE_STATUS_ERROR        0x01 // IDE_REG_ERROR says why
#define IDE_STATUS_DATA_REQUEST 0x08 // Data can be read or written
#define IDE_STATUS_FAULT        0x20
#define IDE_STATUS_BUSY         0x80

// IDE_REG_ERROR
#define IDE_ERROR_ABORTED         0x04 // Mostly because the drive doesn't know the command
#define IDE_ERROR_NOT_FOUND       0x10 // The sector
#define IDE_ERROR_BAD_SECTOR      0x40
#define ATAPI_ERROR_NEEDS_REQUEST 0x20 // Part of the sense key "unit attention" (6), in the 4 high bits

// IDE_REG_DEVICE
#define IDE_DEVICE_DEFAULT 0xA0 // Always 1 on old drives. The 4 low bits are the head, or a part of the sector number.
#define IDE_DEVICE_SLAVE   0x10
#define IDE_DEVICE_LBA     0x40

// IDE_REG_CONTROL
#define IDE_CONTROL_NO_INTERRUPTS 0x02
#define IDE_CONTROL_RESET         0x04 // Of both drives, until it's 0 again
#define IDE_CONTROL_MANY_HEADS    0x08 // Only old drives care, more than 8 heads

// IDE_BUS_MASTER_COMMAND
#define BUS_MASTER_START  0x01
#define BUS_MASTER_TO_RAM 0x08 // Reading. Without it, from the RAM to the drive.

// IDE_BUS_MASTER_STATUS
#define BUS_MASTER_ACTIVE      0x01 // Until everything in dmaTable was transferred
#define BUS_MASTER_ERROR       0x02 // Writing 1 clears it
#define BUS_MASTER_BOTH_DRIVES 0x60 // DMA possible for both drives

// IDE_REG_FEATURE for IDE_CMD_SET_FEATURES, and its values
#define IDE_FEATURE_TRANSFER_MODE 0x03
#define TRANSFER_MODE_PIO         0x08 // Followed by the number of the mode, in the 3 low bits
#define TRANSFER_MODE_UDMA        0x40 // Same

// Words of the answer to IDENTIFY
#define IDENTIFY_CYLINDERS          1
#define IDENTIFY_HEADS              3
#define IDENTIFY_SECTORS_PER_TRACK  6
#define IDENTIFY_SERIAL             10
#define IDENTIFY_FIRMWARE           23
#define IDENTIFY_MODEL              27
#define IDENTIFY_MAX_BLOCK          47 // Low byte: most sectors per block that WRITE MULTIPLE can use
#define IDENTIFY_CAPABILITIES       49
#define IDENTIFY_BLOCK              59 // Sectors per block now, and IDENTIFY_BLOCK_VALID
#define IDENTIFY_SECTOR_COUNT       60 // 2 words
#define IDENTIFY_MIN_PIO_CYCLE      67 // In ns
#define IDENTIFY_SATA               76
#define IDENTIFY_FEATURES           82
#define IDENTIFY_ENABLED_FEATURES   85
#define IDENTIFY_ENABLED_FEATURES_2 86
#define IDENTIFY_UDMA               88 // Low byte: a bit for each mode it can do. High byte: the one in use.
#define IDENTIFY_MASTER_PASSWORD_ID 92
#define IDENTIFY_CABLE              93
#define IDENTIFY_SECTOR_COUNT_48    100 // 4 words
#define IDENTIFY_SECTOR_SIZES       106
#define IDENTIFY_LOGICAL_SIZE       117 // 2 words. The size is in words too.
#define IDENTIFY_SECURITY           128 // See DRIVE_SECURITY_...
#define IDENTIFY_WORDS              256

#define IDENTIFY_CAPABILITIES_LBA 0x0200
#define IDENTIFY_BLOCK_VALID      0x0100
#define IDENTIFY_FEATURES_SMART   0x0001
#define IDENTIFY_FEATURES_2_LBA48 0x0400

// ATAPI commands and answers
#define ATAPI_REQUEST_SENSE  0x03
#define ATAPI_READ           0x28
#define SENSE_LENGTH         12 // At least
#define SENSE_KEY            2  // Position in the answer
#define SENSE_UNIT_ATTENTION 6  // The drive was reset, or the disc was changed

// How many times a DVD drive can ask for attention
#define ATAPI_ATTENTION_TRIES 5

// Goes in the LBA mid and high registers of every SMART command, and comes back if the drive is fine.
#define SMART_SIGNATURE         0xC24F
#define SMART_FAILURE_PREDICTED 0x2CF4

// How long a drive can take to write its cache or to stop, before the power is cut anyway. Also after a reset.
#define IDE_STANDBY_TIMEOUT_TICKS (10 * 1000 * TIMER_TICKS_PER_MS)

// How long a drive can be busy: it may have to spin up first, which can take up to 31 seconds
#define IDE_BUSY_TIMEOUT_TICKS (31 * 1000 * TIMER_TICKS_PER_MS)

// How long a DMA transfer can take
#define IDE_DMA_TIMEOUT_TICKS (10 * 1000 * TIMER_TICKS_PER_MS)

// How many times the status is read before giving up, for a drive that isn't busy but has no data
#define IDE_DATA_TRIES 0x800000

// Returned when there's no drive, or if it stopped answering
#define IDE_NO_ANSWER -1

// The command was accepted, but something went wrong with its data. Worth another try.
#define IDE_DATA_FAILED 2

// What goes in the registers for a command.
// The drive remembers two values for each of the 16 bits ones, the high byte is written first. Only the commands with
// a 48 bits sector number use the high bytes.
typedef struct {
    uint8_t  feature;
    uint16_t count;
    uint16_t lbaLow;
    uint16_t lbaMid;
    uint16_t lbaHigh;
    uint8_t  device;
} IdeRegisters;

// Data of the security commands
typedef struct {
    uint16_t isMaster; // Which password it is
    uint8_t  password[32];
    uint16_t masterPasswordId; // Only to set the master password
    uint8_t  unused[476];
} __attribute__((packed)) SecurityData;

// Tells the bus master where the data goes. An entry can't cross a multiple of 64KB.
typedef struct {
    uint32_t address;
    uint16_t size; // 0 = 64KB
    uint16_t flags;
} DMATableEntry;

#define DMA_TABLE_END 0x8000 // Flag of the last entry

#define MAX_DMA_SECTORS  256
#define DMA_TABLE_LENGTH 3 // For 128KB that start anywhere

// The bus master needs aligned addresses, other data is copied. Structs are packed, so a lot of buffers aren't aligned.
#define UNALIGNED_SECTORS 32

#define UDMA_TRIES 3 // Before PIO

static volatile DMATableEntry dmaTable[DMA_TABLE_LENGTH] __attribute__((aligned(32)));

// For the registers, and everything else that both drives share. Everything in BootIde.h that uses them holds it: a thread can
// yield in the middle of a command.
static Lock                   driveLock;

// Before that, only PIO: if UDMA is stuck, both drives have to be reset, and the slave wouldn't be found after that
static bool                   isInitDone;

DriveInfo                     driveInfo[2];

// Returns 0, 1 if the last command failed, or IDE_NO_ANSWER
static int                    waitNotBusy(void) {
    const uint32_t start = IoInputDword(TIMER_PORT);

    while (true) {
        const uint8_t status = IoInputByte(IDE_REG_STATUS);

        if (status == 0 || (status & IDE_STATUS_FAULT)) {
            return IDE_NO_ANSWER;
        }
        if ((status & IDE_STATUS_BUSY) == 0 || (status & IDE_STATUS_DATA_REQUEST)) {
            return status & IDE_STATUS_ERROR;
        }
        if (IoInputDword(TIMER_PORT) - start > IDE_BUSY_TIMEOUT_TICKS) {
            debugSPIPrint(DEBUG_IDE_DRIVER, "The drive stays busy, giving up.\n");
            return IDE_NO_ANSWER;
        }
        yieldThread(); // Right before the status is read again: the main loop can take longer than the timeout
    }
}

// Like waitNotBusy(), with less patience, and without looking at errors. Returns false if it stays busy.
static bool waitUntilIdle(void) {
    const uint32_t start = IoInputDword(TIMER_PORT);

    wait_us_blocking(1); // The status takes 400ns to be valid after a command
    while (IoInputByte(IDE_REG_STATUS) & IDE_STATUS_BUSY) {
        if (IoInputDword(TIMER_PORT) - start > IDE_STANDBY_TIMEOUT_TICKS) {
            return false;
        }
        yieldThread();
    }
    return true;
}

// Returns false if the drive doesn't want to send or receive data
static bool waitForData(void) {
    uint8_t status = 0;

    for (uint32_t i = 0; i < IDE_DATA_TRIES; i++) {
        status = IoInputByte(IDE_REG_STATUS);
        if ((status & (IDE_STATUS_BUSY | IDE_STATUS_DATA_REQUEST)) == IDE_STATUS_DATA_REQUEST) {
            return (status & IDE_STATUS_ERROR) == 0;
        }
    }
    debugSPIPrint(DEBUG_IDE_DRIVER, "The drive has no data, status %02X\n", status);
    return false;
}

static bool hasError(void) {
    return IoInputByte(IDE_REG_STATUS) & IDE_STATUS_ERROR;
}

// Doesn't wait for the drive to do anything with it. Returns false if the drive doesn't answer.
static bool startCommand(const ide_command_t command, const IdeRegisters* registers) {
    if (waitNotBusy() == IDE_NO_ANSWER) { // An error of the previous command doesn't matter, this one clears it
        debugSPIPrint(DEBUG_IDE_DRIVER, "No answer before command %02X, error %02X\n", command, IoInputByte(IDE_REG_ERROR));
        return false;
    }

    IoOutputByte(IDE_REG_FEATURE, registers->feature);

    IoOutputByte(IDE_REG_COUNT, registers->count >> 8);
    IoOutputByte(IDE_REG_LBA_LOW, registers->lbaLow >> 8);
    IoOutputByte(IDE_REG_LBA_MID, registers->lbaMid >> 8);
    IoOutputByte(IDE_REG_LBA_HIGH, registers->lbaHigh >> 8);

    IoOutputByte(IDE_REG_COUNT, registers->count & 0xff);
    IoOutputByte(IDE_REG_LBA_LOW, registers->lbaLow & 0xff);
    IoOutputByte(IDE_REG_LBA_MID, registers->lbaMid & 0xff);
    IoOutputByte(IDE_REG_LBA_HIGH, registers->lbaHigh & 0xff);

    IoOutputByte(IDE_REG_DEVICE, registers->device);
    IoOutputByte(IDE_REG_COMMAND, command); // Starts it, has to be the last one
    return true;
}

// Returns 0, 1 if the drive refused the command, or IDE_NO_ANSWER
static int sendCommand(const ide_command_t command, const IdeRegisters* registers) {
    int result;

    if (startCommand(command, registers) == false) {
        return IDE_NO_ANSWER;
    }
    result = waitNotBusy();
    if (result != 0) {
        debugSPIPrint(DEBUG_IDE_DRIVER, "Command %02X failed: %d, error %02X\n", command, result, IoInputByte(IDE_REG_ERROR));
    }
    return result;
}

static void writeWords(const void* buffer, const uint32_t size) {
    const uint16_t* words = buffer;

    for (uint32_t i = 0; i < size / 2; i++) {
        IoOutputWord(IDE_REG_DATA, words[i]);
    }
}

// Returns 0 if it worked
static int readData(void* buffer, const uint32_t size) {
    uint16_t* words = buffer;

    if (waitForData() == false) {
        debugSPIPrint(DEBUG_IDE_DRIVER, "Data not ready..\n");
        return 1;
    }
    for (uint32_t i = 0; i < size / 2; i++) {
        words[i] = IoInputWord(IDE_REG_DATA);
    }

    IoInputByte(IDE_REG_STATUS); // The drive needs a moment to update it
    if (hasError()) {
        debugSPIPrint(DEBUG_IDE_DRIVER, "Ended with an error.\n");
        return 1;
    }
    return 0;
}

// Returns 0 if it worked
static int writeData(const void* buffer, const uint32_t size) {
    waitForData();
    writeWords(buffer, size);
    if (waitNotBusy() != 0 || hasError()) {
        debugSPIPrint(DEBUG_IDE_DRIVER, "The drive didn't accept the data.\n");
        return 1;
    }
    return 0;
}

static uint8_t getSlaveBit(const int driveId) {
    return driveId == 1 ? IDE_DEVICE_SLAVE : 0;
}

// To start with, for any command
static IdeRegisters getRegisters(const int driveId) {
    const IdeRegisters registers = {
        .count  = 1,
        .device = IDE_DEVICE_DEFAULT | getSlaveBit(driveId),
    };
    return registers;
}

// The status is the one of that drive from now on. Returns the registers to start with.
static IdeRegisters selectDrive(const int driveId) {
    const IdeRegisters registers = getRegisters(driveId);

    IoOutputByte(IDE_REG_DEVICE, registers.device);
    wait_us_blocking(1); // The status takes 400ns to be valid
    return registers;
}

// Gets IDENTIFY_WORDS words. Returns 0 if it worked.
static int identifyDrive(const int driveId, uint16_t* identify) {
    const IdeRegisters registers = getRegisters(driveId);

    return sendCommand(IDE_CMD_IDENTIFY, &registers) || readData(identify, IDENTIFY_WORDS * 2);
}

// ATAPI: the commands are packets of 12 bytes, that are sent as the data of another command

static int writePacket(const uint8_t* packet) {
    waitForData();
    wait_us_blocking(1);
    if (hasError()) {
        return 1;
    }

    writeWords(packet, ATAPI_PACKET_SIZE);
    if (hasError()) {
        return 1;
    }

    wait_us_blocking(1);
    if (waitNotBusy() != 0) {
        debugSPIPrint(DEBUG_IDE_DRIVER, "The drive didn't accept the packet.\n");
        return 1;
    }
    wait_us_blocking(1);
    return hasError();
}

// Returns the size of the answer that is ready to be read, or 0 if it failed
static int sendPacket(const int driveId, const uint8_t* packet) {
    IdeRegisters registers = selectDrive(driveId);

    // The most that the drive can send at a time
    registers.lbaMid       = ATAPI_SECTOR_SIZE & 0xff;
    registers.lbaHigh      = ATAPI_SECTOR_SIZE >> 8;
    if (sendCommand(IDE_CMD_ATAPI_PACKET, &registers) || writePacket(packet) || waitForData() == false) {
        return 0;
    }
    const int low = IoInputByte(IDE_REG_LBA_MID);
    return low | (IoInputByte(IDE_REG_LBA_HIGH) << 8);
}

// Asks the drive why it failed, which also clears the error. Returns the size of the answer, or 0 if there's none.
static int readSense(const int driveId, uint8_t* buffer, const int size) {
    const uint8_t packet[ATAPI_PACKET_SIZE] = {ATAPI_REQUEST_SENSE, 0, 0, 0, 0xfe}; // The last one is the most it can send
    int           length                    = sendPacket(driveId, packet);

    if (length > size) {
        length = size;
    }
    if (length > 0) {
        readData(buffer, length);
    }
    return length;
}

// A drive that was reset refuses everything else until this is done
static void clearAtapiReset(const int driveId) {
    uint8_t sense[128];

    sense[SENSE_KEY] = SENSE_UNIT_ATTENTION; // Ask again if the answer can't be read
    for (int i = 0; i < ATAPI_ATTENTION_TRIES && sense[SENSE_KEY] == SENSE_UNIT_ATTENTION; i++) {
        if (readSense(driveId, sense, sizeof(sense)) < SENSE_LENGTH) {
            break;
        }
    }
}

// What the answer to IDENTIFY says

// Unused on IDE drives
static bool isSATADrive(const uint16_t* identify) {
    return identify[IDENTIFY_SATA] != 0x0000 && identify[IDENTIFY_SATA] != 0xffff;
}

// Number of conductors of the IDE cable according to one drive: 40, 80 or 0 if the drive can't tell.
static uint8_t getCableConductors(const DriveInfo* info, const uint16_t* identify) {
    // Bits 15:14 = 01 means the word is valid, bit 13 = 1 means 80-conductor cable detected.
    const uint16_t cable = identify[IDENTIFY_CABLE] & 0xe000;

    if (cable == 0x6000) {
        return 80;
    }
    // Drives that can't detect the cable say 40 too. A SATA drive behind an adapter isn't connected to it, and DVD drives
    // don't need more than 40.
    if (cable == 0x4000 && info->isSATA == false && info->isAtapi == false) {
        return 40;
    }
    return 0;
}

// Both drives share the cable. If they disagree, trust the one that detected 80 conductors, like Linux does.
static uint8_t getSharedCableConductors(uint8_t master, uint8_t slave) {
    return master > slave ? master : slave;
}

// Until the slave gets its first command, it can hold the wire that the master detects the cable with. It says 40 then, so it's
// asked again once both of them are found. Linux asks the slave first for the same reason.
static void detectCableAgain(void) {
    uint16_t identify[IDENTIFY_WORDS];

    if (isHardDrive(0) && driveInfo[1].exists && driveInfo[0].cableConductors != 80 && identifyDrive(0, identify) == 0) {
        driveInfo[0].cableConductors = getCableConductors(&driveInfo[0], identify);
    }
}

// Bits 15:14 = 01 means the word is valid. Drives that don't have it use 512 bytes sectors.
static void readSectorSizes(DriveInfo* info, const uint16_t* identify) {
    const uint16_t sizes    = identify[IDENTIFY_SECTOR_SIZES];
    const bool     isValid  = (sizes & 0xc000) == 0x4000;

    info->logicalSectorSize = 512;
    if (isValid && (sizes & (1 << 12))) { // Logical sectors longer than 512 bytes
        info->logicalSectorSize = (identify[IDENTIFY_LOGICAL_SIZE] | ((uint32_t)identify[IDENTIFY_LOGICAL_SIZE + 1] << 16)) * 2;
    }

    info->physicalSectorSize = info->logicalSectorSize;
    if (isValid && (sizes & (1 << 13))) { // 2^(bits 3:0) logical sectors per physical sector
        info->physicalSectorSize <<= sizes & 0x000f;
    }
}

static void readSecurityState(DriveInfo* info, const uint16_t* identify) {
    info->securityState    = identify[IDENTIFY_SECURITY];
    info->masterPasswordId = identify[IDENTIFY_MASTER_PASSWORD_ID];
}

static void readSMARTState(DriveInfo* info, const uint16_t* identify) {
    info->hasSMART       = identify[IDENTIFY_FEATURES] & IDENTIFY_FEATURES_SMART;
    info->isSMARTEnabled = info->hasSMART && (identify[IDENTIFY_ENABLED_FEATURES] & IDENTIFY_FEATURES_SMART);
}

// Each word has two characters, the first one is in the high byte. Returns the length, without the spaces at the end.
static uint8_t readText(uint8_t* text, const uint16_t* words, int length) {
    for (int i = 0; i < length; i += 2) {
        text[i]     = words[i / 2] >> 8;
        text[i + 1] = words[i / 2];
    }
    while (length > 0 && text[length - 1] == ' ') {
        length--;
    }
    text[length] = '\0';
    return length;
}

static void readDriveInfo(DriveInfo* info, const uint16_t* identify) {
    info->cylinders       = identify[IDENTIFY_CYLINDERS];
    info->heads           = identify[IDENTIFY_HEADS];
    info->sectorsPerTrack = identify[IDENTIFY_SECTORS_PER_TRACK];
    info->hasLBA          = identify[IDENTIFY_CAPABILITIES] & IDENTIFY_CAPABILITIES_LBA;
    info->udmaModes       = identify[IDENTIFY_UDMA];
    info->isSATA          = isSATADrive(identify);
    info->cableConductors = getCableConductors(info, identify);
    debugSPIPrint(DEBUG_IDE_DRIVER, "Cable detection: word 93=%04X, word 76=%04X, conductors=%u\n", identify[IDENTIFY_CABLE], identify[IDENTIFY_SATA], info->cableConductors);
    readSectorSizes(info, identify);

    // Word 83 says if the drive can use 48 bits, and word 86 if it's enabled. Some drives don't set the first one.
    if (identify[IDENTIFY_ENABLED_FEATURES_2] & IDENTIFY_FEATURES_2_LBA48) {
        memcpy(&info->sectorCount, &identify[IDENTIFY_SECTOR_COUNT_48], 8);
    } else {
        info->sectorCount = identify[IDENTIFY_SECTOR_COUNT] | ((uint32_t)identify[IDENTIFY_SECTOR_COUNT + 1] << 16);
    }

    info->serialLength = readText(info->serial, &identify[IDENTIFY_SERIAL], sizeof(info->serial) - 1);
    info->modelLength  = readText(info->model, &identify[IDENTIFY_MODEL], sizeof(info->model) - 1);
    readText(info->firmware, &identify[IDENTIFY_FIRMWARE], sizeof(info->firmware) - 1);
}

static void printDriveInfo(const int driveId) {
    const DriveInfo* info      = &driveInfo[driveId];
    const uint32_t   megabytes = ((info->sectorCount / 1000) * 512) / 1000;

    (void)megabytes; // Without the debug messages

    debugSPIPrint(DEBUG_IDE_DRIVER, "hd%c: %s\n", driveId + 'a', info->isAtapi ? "ATAPI" : "HDD");
    debugSPIPrint(DEBUG_IDE_DRIVER, "    %s\n", info->model);
    debugSPIPrint(DEBUG_IDE_DRIVER, "    %s\n", info->serial);
    debugSPIPrint(DEBUG_IDE_DRIVER, "    %s\n", info->firmware);
    debugSPIPrint(DEBUG_IDE_DRIVER, "    %u.%uGB\n", megabytes / 1000, megabytes % 1000);
}

// Detection and setup, at boot

// ATAPI drives refuse IDENTIFY, and leave this in the registers
static bool hasAtapiSignature(void) {
    const uint8_t mid  = IoInputByte(IDE_REG_LBA_MID);
    const uint8_t high = IoInputByte(IDE_REG_LBA_HIGH);

    return (mid == 0x14 && high == 0xEB) || (mid == 0x69 && high == 0x96);
}

// Finds out if there's a drive, and if it's a hard drive or ATAPI. Returns false if there's none that can be used.
static bool detectDrive(const int driveId, uint16_t* identify) {
    const IdeRegisters registers = getRegisters(driveId);
    const int          result    = sendCommand(IDE_CMD_IDENTIFY, &registers);

    if (result == IDE_NO_ANSWER) {
        debugSPIPrint(DEBUG_IDE_DRIVER, "No device at %s position. Halting init.\n", driveId ? "slave" : "master");
        return false;
    }
    if (result != 0) {
        if (hasAtapiSignature() == false) {
            debugSPIPrint(DEBUG_IDE_DRIVER, "Unknown device at %s position. Halting init.\n", driveId ? "slave" : "master");
            return false;
        }
        if (sendCommand(IDE_CMD_PACKET_IDENTIFY, &registers)) {
            debugSPIPrint(DEBUG_IDE_DRIVER, "ATAPI IDENTIFY command returned error. Drive not detected. Halting!\n");
            return false;
        }
        driveInfo[driveId].isAtapi = true;
    }
    return readData(identify, IDENTIFY_WORDS * 2) == 0;
}

static void unlockDrive(const int driveId) {
    uint8_t password[DRIVE_PASSWORD_LENGTH] = {0};

    CalculateDrivePassword(driveId, password, &eeprom);
    debugSPIPrint(DEBUG_IDE_DRIVER, "Drive requires SECURITY_UNLOCK\n");
    debugSPIPrint(DEBUG_IDE_DRIVER, "Calculated password: %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X\n",
                  password[0], password[1], password[2], password[3], password[4], password[5], password[6], password[7],
                  password[8], password[9], password[10], password[11], password[12], password[13], password[14], password[15],
                  password[16], password[17], password[18], password[19]);
    BootIdeSendPassword(driveId, IDE_CMD_SECURITY_UNLOCK, password, false);
}

// WRITE MULTIPLE has to be enabled, with the number of sectors per block. Returns false if the drive refuses.
static bool enableWriteMultiple(const int driveId, const uint8_t sectorsPerBlock) {
    IdeRegisters registers = selectDrive(driveId);
    uint16_t     identify[IDENTIFY_WORDS];

    registers.count = sectorsPerBlock;
    if (sendCommand(IDE_CMD_SET_MULTIPLE_MODE, &registers) || identifyDrive(driveId, identify)) {
        return false;
    }
    if ((identify[IDENTIFY_BLOCK] & 0x01FF) == (IDENTIFY_BLOCK_VALID | sectorsPerBlock)) {
        driveInfo[driveId].sectorsPerBlock = sectorsPerBlock;
    }
    return true;
}

static void setupWriteMultiple(const int driveId, const uint16_t* identify) {
    const uint8_t sectorsPerBlock = identify[IDENTIFY_MAX_BLOCK] & 0x00FF;

    debugSPIPrint(DEBUG_IDE_DRIVER, "HDD support multiple sector transfers of %u sectors per command\n", sectorsPerBlock);
    if ((identify[IDENTIFY_BLOCK] & 0x01FF) == (IDENTIFY_BLOCK_VALID | sectorsPerBlock)) { // Already enabled
        driveInfo[driveId].sectorsPerBlock = sectorsPerBlock;
    } else if (enableWriteMultiple(driveId, sectorsPerBlock) == false) {
        printk("\n\n\n\n\n\n\n\nUnable to change Multimode's sectors per block.");
        debugSPIPrint(DEBUG_IDE_DRIVER, "Unable to change Multimode's sectors per block.\n");
        wait_ms(3000);
    }
}

// Select the fastest of PIO modes 0 and 1 that the drive can do. minCycle is in ns.
static void setPIOMode(const int driveId, const uint16_t minCycle) {
    // PCI register 0x58 has the timings of the controller, a byte for each of 4 drives:
    //     Mode 0: active pulse width = 330ns, minimum recovery time = 270ns. Total cycle time = 600ns.
    //     Mode 1: active pulse width = 210ns, minimum recovery time = 180ns. Total cycle time = 383ns.
    // AMD-766 datasheet notes that C1A4C register(0x5C) should be left to default value when using PIO.
    const int    mode      = minCycle <= 383 ? 1 : 0;
    IdeRegisters registers = selectDrive(driveId);

    debugSPIPrint(DEBUG_IDE_DRIVER, "Minimum PIO cycle for HDD is %u. Setting PIO mode %u.\n", minCycle, mode);
    IoOutputByte(IDE_BUS_MASTER_STATUS, BUS_MASTER_BOTH_DRIVES | BUS_MASTER_ERROR);
    IoOutputByte(IDE_REG_CONTROL, IDE_CONTROL_MANY_HEADS);

    registers.feature = IDE_FEATURE_TRANSFER_MODE;
    registers.count   = TRANSFER_MODE_PIO | mode;
    if (sendCommand(IDE_CMD_SET_FEATURES, &registers)) {
        debugSPIPrint(DEBUG_IDE_DRIVER, "BootIdeSetPIOMode:Drive %d: Cannot set PIO mode.\n", driveId);
        printk("\nBootIdeSetPIOMode:Drive %d: Cannot set PIO mode.\n", driveId);
    }
    PciWriteDword(BUS_0, DEV_IDE, IDE_PIO_TIMING, mode == 1 ? 0x65656565 : 0xA8A8A8A8);
}

static void initHardDrive(const int driveId, const uint16_t* identify) {
    DriveInfo* info = &driveInfo[driveId];

    readSecurityState(info, identify);
    if (isXBE() == false && isDriveLocked(driveId)) {
        unlockDrive(driveId);
    }

    setupWriteMultiple(driveId, identify);
    setPIOMode(driveId, identify[IDENTIFY_MIN_PIO_CYCLE]);

    if (isDriveLocked(driveId) == false) {
        debugSPIPrint(DEBUG_IDE_DRIVER, "HDD is not locked. Looking for an Xbox file system.\n");
        if (FATXCheckBRFR(driveId)) {
            debugSPIPrint(DEBUG_IDE_DRIVER, "Drive is FATX: %u\n", info->isFATX);
            info->hasPartitionTable = FATXCheckMBR(driveId);
        }
    }

    readSMARTState(info, identify);
    debugSPIPrint(DEBUG_IDE_DRIVER, "S.M.A.R.T.: supported=%u, enabled=%u\n", info->hasSMART, info->isSMARTEnabled);
}

static void initDrive(const int driveId) {
    DriveInfo* info = &driveInfo[driveId];
    uint16_t   identify[IDENTIFY_WORDS];

    debugSPIPrint(DEBUG_IDE_DRIVER, "IDE init for %s drive\n", driveId ? "Slave" : "Master");
    memset(info, 0, sizeof(*info));
    info->sectorCount = 1;

    IoOutputByte(IDE_REG_CONTROL, IDE_CONTROL_NO_INTERRUPTS);
    if (detectDrive(driveId, identify) == false) {
        return;
    }

    textColor = getTheme()->dimText;
    readDriveInfo(info, identify);
    info->exists = true;
    printDriveInfo(driveId);

    if (info->isAtapi == false) {
        initHardDrive(driveId, identify);
    } else if (isXBE() == false) {
        debugSPIPrint(DEBUG_IDE_DRIVER, "Reset ATAPI device specific requirement from cold boot.\n");
        clearAtapiReset(driveId);
    }
}

// Fastest mode of the master drive. More than UDMA2 needs 80 conductors.
static int getBestUDMAMode(const uint8_t conductors) {
    int mode = 5;

    if (conductors != 80) {
        return 2;
    }
    while (mode > 0 && (driveInfo[0].udmaModes & (1 << mode)) == 0) {
        mode--;
    }
    return mode;
}

void BootIdeInit(void) {
    HOLD_LOCK(&driveLock);
    isInitDone = false;
    IoOutputByte(IDE_BUS_MASTER_COMMAND, 0x00); // stop bus mastering
    IoOutputByte(IDE_BUS_MASTER_STATUS, BUS_MASTER_BOTH_DRIVES | BUS_MASTER_ERROR);

    initDrive(0);
    initDrive(1);
    if (driveInfo[0].exists) {
        // Go back to the master. If there's no slave, leaving it selected makes the next command fail.
        selectDrive(0);
    }

    detectCableAgain();
    const uint8_t conductors     = getSharedCableConductors(driveInfo[0].cableConductors, driveInfo[1].cableConductors);
    driveInfo[0].cableConductors = conductors;
    driveInfo[1].cableConductors = conductors;
    isInitDone                   = true;
    debugSPIPrint(DEBUG_IDE_DRIVER, "IDE cable conductors: %u (0 = unknown)\n", conductors);

    const int udmaMode = getBestUDMAMode(conductors);
    (void)udmaMode; // Without the debug messages
    debugSPIPrint(DEBUG_IDE_DRIVER, "IDE init done for both Master and Slave. UDMA%d is possible.\n", udmaMode);
}

// Passwords

static int sendSecurityCommand(const int driveId, const ide_command_t command, const SecurityData* data) {
    const IdeRegisters registers = getRegisters(driveId);

    return sendCommand(command, &registers) || writeData(data, sizeof(*data));
}

static int updateSecurityState(const int driveId) {
    uint16_t identify[IDENTIFY_WORDS];

    if (identifyDrive(driveId, identify)) {
        return 1;
    }
    readSecurityState(&driveInfo[driveId], identify);
    return 0;
}

// The drive is locked in high security mode, not in maximum security mode. This means that if the normal (user)
// password gets lost, the master password can still unlock it.
int BootIdeSetPassword(const int driveId, const uint8_t* password) {
    HOLD_LOCK(&driveLock);
    SecurityData master = {.isMaster = 1, .password = "TEAMASSEMBLY"};
    SecurityData user   = {.isMaster = 0};

    if (driveInfo[driveId].masterPasswordId != 0xFFFF) { // Keep the same one
        master.masterPasswordId = driveInfo[driveId].masterPasswordId;
    }
    memcpy(user.password, password, DRIVE_PASSWORD_LENGTH);

    // The master password first, in case it's needed in an emergency
    if (sendSecurityCommand(driveId, IDE_CMD_SECURITY_SET_PASSWORD, &master)) {
        printk("\nSetting Master Password failed.");
        return 1;
    }
    if (sendSecurityCommand(driveId, IDE_CMD_SECURITY_SET_PASSWORD, &user)) {
        return 1;
    }
    return updateSecurityState(driveId);
}

int BootIdeSendPassword(const int driveId, const ide_command_t command, const void* password, const bool isMaster) {
    HOLD_LOCK(&driveLock);
    SecurityData data   = {.isMaster = isMaster};
    uint32_t     length = DRIVE_PASSWORD_LENGTH;

    if (isMaster) {
        length = strlen(password);
        if (length > sizeof(data.password)) {
            length = sizeof(data.password);
        }
    }
    memcpy(data.password, password, length);

    if (sendSecurityCommand(driveId, command, &data)) {
        updateSecurityState(driveId); // After too many wrong passwords, the drive is locked out
        return 1;
    }
    debugSPIPrint(DEBUG_IDE_DRIVER, "Security change command sent. Refreshing drives properties.\n");
    return updateSecurityState(driveId);
}

// The EEPROM has a key, and every drive gets another password from it because of its model and serial number
bool CalculateDrivePassword(const int driveId, uint8_t* password, const EEPROMDATA* source) {
    const DriveInfo* info = &driveInfo[driveId];
    DecryptedEEPROM  decrypted;

    if (decryptEEPROMData(source, &decrypted) == EEPROM_EncryptInvalid) {
        return false;
    }

    hashWithKey(decrypted.HDDKey, sizeof(decrypted.HDDKey), info->model, info->modelLength, info->serial, info->serialLength, password);
    return true;
}

// Reading and writing

static bool isValidDrive(const int driveId) {
    return driveId == 0 || driveId == 1;
}

// Selects a hard drive. Returns the registers that say which sectors it is.
static IdeRegisters prepareTransfer(const int driveId, const uint64_t sector, const uint32_t count, const bool use48bits) {
    const DriveInfo* info      = &driveInfo[driveId];
    IdeRegisters     registers = selectDrive(driveId);

    IoOutputByte(IDE_REG_CONTROL, IDE_CONTROL_NO_INTERRUPTS | (info->heads > 8 ? IDE_CONTROL_MANY_HEADS : 0));

    if (use48bits) {
        registers.count   = count;
        registers.lbaLow  = (sector & 0xff) | ((sector >> 24) & 0xff) << 8;
        registers.lbaMid  = ((sector >> 8) & 0xff) | ((sector >> 32) & 0xff) << 8;
        registers.lbaHigh = ((sector >> 16) & 0xff) | ((sector >> 40) & 0xff) << 8;
        registers.device  = IDE_DEVICE_LBA | getSlaveBit(driveId); // Without the default bits
        return registers;
    }

    registers.count = count & 0xff; // 0 = 256 sectors
    if (info->hasLBA) {
        registers.lbaLow  = sector & 0xff;
        registers.lbaMid  = (sector >> 8) & 0xff;
        registers.lbaHigh = (sector >> 16) & 0xff;
        registers.device |= IDE_DEVICE_LBA | ((sector >> 24) & 0x0f);
    } else {
        const uint32_t track    = sector / info->sectorsPerTrack;
        const uint32_t cylinder = track / info->heads;

        registers.lbaLow        = 1 + sector % info->sectorsPerTrack;
        registers.lbaMid        = cylinder & 0xff;
        registers.lbaHigh       = (cylinder >> 8) & 0xff;
        registers.device |= (track % info->heads) & 0x0f;
    }
    return registers;
}

static int readAtapiSector(const int driveId, void* buffer, const uint32_t sector, const int size) {
    const uint8_t packet[ATAPI_PACKET_SIZE] = {ATAPI_READ, 0, sector >> 24, sector >> 16, sector >> 8, sector, 0, 0, 1}; // 1 sector
    uint8_t       sense[256];
    int           length;

    if (size < ATAPI_SECTOR_SIZE) {
        return 1;
    }

    selectDrive(driveId);
    if (hasError() && (IoInputByte(IDE_REG_ERROR) & ATAPI_ERROR_NEEDS_REQUEST)) { // Left by the previous command
        readSense(driveId, sense, sizeof(sense));
    }

    length = sendPacket(driveId, packet);
    if (length == 0) {
        return 1;
    }
    if (length > ATAPI_SECTOR_SIZE) {
        length = ATAPI_SECTOR_SIZE;
    }
    if (readData(buffer, length) || length < ATAPI_SECTOR_SIZE) { // Error or incomplete sector
        return IDE_DATA_FAILED;
    }
    return 0;
}

static int readHardDriveSector(const int driveId, void* buffer, const uint64_t sector, const int offset, const int size) {
    const bool         use48bits = sector >= IDE_LBA48_START;
    const IdeRegisters registers = prepareTransfer(driveId, sector, 1, use48bits);
    uint8_t            data[IDE_SECTOR_SIZE];

    if (sendCommand(use48bits ? IDE_CMD_READ_EXT : IDE_CMD_READ, &registers)) {
        return 1;
    }
    if (size == IDE_SECTOR_SIZE) {
        return readData(buffer, IDE_SECTOR_SIZE) ? IDE_DATA_FAILED : 0;
    }
    if (readData(data, IDE_SECTOR_SIZE)) {
        return IDE_DATA_FAILED;
    }
    memcpy(buffer, data + offset, size);
    return 0;
}

int BootIdeReadSectorPIO(const int driveId, void* buffer, const uint64_t sector, int offset, int size) {
    HOLD_LOCK(&driveLock);
    int status = IDE_DATA_FAILED;

    if (isValidDrive(driveId) == false) {
        return 1;
    }
    if (driveInfo[driveId].exists == false) {
        return 4;
    }

    // The drive won't send the data of a failed command later on, the whole command has to be sent again.
    // Give up at some point, the sector may just be unreadable.
    for (int i = 0; i < 5 && status == IDE_DATA_FAILED; i++) {
        if (i > 0) {
            wait_ms(50);
        }
        if (driveInfo[driveId].isAtapi) {
            status = readAtapiSector(driveId, buffer, sector, size);
        } else {
            status = readHardDriveSector(driveId, buffer, sector, offset, size);
        }
    }
    return status;
}

// UDMA: the data goes straight from the drive to the RAM or back, a lot faster than with PIO

// The drive and the controller need the same mode
static bool setUDMAMode(const int driveId, const int mode) {
    // Of the controller, for UDMA0 to 5
    static const uint8_t timings[] = {0xC2, 0xC1, 0xC0, 0xC4, 0xC5, 0xC6};
    IdeRegisters         registers = selectDrive(driveId);
    uint16_t             identify[IDENTIFY_WORDS];

    driveInfo[driveId].isUDMAEnabled = false;
    if (mode < 0 || mode > MAX_UDMA_MODE || (driveInfo[driveId].udmaModes & (1 << mode)) == 0) {
        return false;
    }
    registers.feature = IDE_FEATURE_TRANSFER_MODE;
    registers.count   = TRANSFER_MODE_UDMA | mode;
    if (sendCommand(IDE_CMD_SET_FEATURES, &registers) || identifyDrive(driveId, identify)) {
        return false;
    }
    PciWriteByte(BUS_0, DEV_IDE, IDE_UDMA_TIMING + (driveId == 0 ? 3 : 2), timings[mode]);
    driveInfo[driveId].isUDMAEnabled = (identify[IDENTIFY_UDMA] >> 8) & (1 << mode);
    return driveInfo[driveId].isUDMAEnabled;
}

static bool enableUDMA(const int driveId) {
    return setUDMAMode(driveId, UDMA_MODE);
}

bool BootIdeSetUDMAMode(const int driveId, const int mode) {
    HOLD_LOCK(&driveLock);
    return isValidDrive(driveId) && isHardDrive(driveId) && setUDMAMode(driveId, mode);
}

static void setDMATable(const void* buffer, uint32_t size) {
    uint32_t address = (uint32_t)buffer;

    for (int i = 0; size > 0; i++) {
        const uint32_t untilLimit = 0x10000 - address % 0x10000;
        const uint32_t part       = size < untilLimit ? size : untilLimit;

        dmaTable[i].address       = address;
        dmaTable[i].size          = part;
        address += part;
        size -= part;
        dmaTable[i].flags = size == 0 ? DMA_TABLE_END : 0;
    }
}

// Returns true if everything was transferred. The drive can still have an error, for example a bad checksum.
static bool waitForDMA(void) {
    const uint32_t start = IoInputDword(TIMER_PORT);

    wait_us_blocking(1); // The status takes 400ns to be valid after a command
    while (IoInputByte(IDE_REG_STATUS_2) & (IDE_STATUS_BUSY | IDE_STATUS_DATA_REQUEST)) {
        if ((IoInputByte(IDE_BUS_MASTER_STATUS) & BUS_MASTER_ERROR) || IoInputDword(TIMER_PORT) - start > IDE_DMA_TIMEOUT_TICKS) {
            return false;
        }
        wait_us_blocking(20);
        yieldThread();
    }
    wait_us_blocking(20); // The controller may still have the end of the data
    return (IoInputByte(IDE_BUS_MASTER_STATUS) & (BUS_MASTER_ACTIVE | BUS_MASTER_ERROR)) == 0;
}

// What a reset changes. Returns false if the drive can't be used anymore.
static bool restoreDrive(const int driveId) {
    DriveInfo*         info      = &driveInfo[driveId];
    const IdeRegisters registers = selectDrive(driveId);
    uint16_t           identify[IDENTIFY_WORDS];

    info->isUDMAEnabled   = false;
    info->sectorsPerBlock = 0;
    if (waitUntilIdle() == false) {
        return false;
    }
    if (info->isAtapi) {
        // Its status is 0 after a reset, like without a drive. That ends with this command.
        IoOutputByte(IDE_REG_COMMAND, IDE_CMD_PACKET_IDENTIFY);
        if (waitUntilIdle() == false || readData(identify, sizeof(identify))) {
            return false;
        }
        clearAtapiReset(driveId);
        return true;
    }
    if (sendCommand(IDE_CMD_IDENTIFY, &registers) || readData(identify, sizeof(identify))) {
        return false;
    }
    setupWriteMultiple(driveId, identify);
    setPIOMode(driveId, identify[IDENTIFY_MIN_PIO_CYCLE]);
    return true;
}

// For a drive that still wants to send data after a failed transfer. It would mix it up with the next command.
static void resetBothDrives(void) {
    debugSPIPrint(DEBUG_IDE_DRIVER, "Resetting the drives\n");
    IoOutputByte(IDE_REG_CONTROL, IDE_CONTROL_NO_INTERRUPTS | IDE_CONTROL_RESET);
    wait_us_blocking(10);
    IoOutputByte(IDE_REG_CONTROL, IDE_CONTROL_NO_INTERRUPTS);
    wait_us_blocking(2000);

    for (int i = 0; i < 2; i++) {
        if (driveInfo[i].exists && restoreDrive(i) == false) {
            printk("\nThe %s drive doesn't answer anymore, please restart.", i ? "slave" : "master");
            driveInfo[i].exists = false;
        }
    }
    if (driveInfo[0].exists) {
        selectDrive(0);
    }
}

// The status registers after a failed transfer
typedef struct {
    uint8_t controller;
    uint8_t drive;
    uint8_t error;
} UDMAError;

static ide_command_t getUDMACommand(const bool isWrite, const bool use48bits) {
    if (isWrite) {
        return use48bits ? IDE_CMD_WRITE_DMA_EXT : IDE_CMD_WRITE_DMA;
    }
    return use48bits ? IDE_CMD_READ_DMA_EXT : IDE_CMD_READ_DMA;
}

// Needs setUDMAMode() before. The buffer only changes when reading.
static bool transferUDMA(const int driveId, const void* buffer, const uint64_t sector, const uint32_t count, const bool isWrite, UDMAError* error) {
    // Big drives get every write with 48 bits. The speed test only writes at the start of the drive, that way it tests the
    // command that the rest of the drive needs.
    const bool         use48bits = sector + count > IDE_LBA48_START || (isWrite && driveInfo[driveId].sectorCount > IDE_LBA48_START);
    const uint8_t      direction = isWrite ? 0 : BUS_MASTER_TO_RAM;
    const IdeRegisters registers = prepareTransfer(driveId, sector, count, use48bits);

    setDMATable(buffer, count * IDE_SECTOR_SIZE);
    IoOutputDword(IDE_BUS_MASTER_TABLE, (uint32_t)dmaTable);
    IoOutputByte(IDE_BUS_MASTER_COMMAND, direction);
    IoOutputByte(IDE_BUS_MASTER_STATUS, BUS_MASTER_BOTH_DRIVES | BUS_MASTER_ERROR);
    __asm__ __volatile__("" : : : "memory"); // The controller reads the buffer, the compiler can't know that

    bool isComplete = startCommand(getUDMACommand(isWrite, use48bits), &registers);
    if (isComplete) {
        IoOutputByte(IDE_BUS_MASTER_COMMAND, direction | BUS_MASTER_START);
        isComplete = waitForDMA();
    }
    error->controller = IoInputByte(IDE_BUS_MASTER_STATUS);
    IoOutputByte(IDE_BUS_MASTER_COMMAND, direction); // Stop
    __asm__ __volatile__("" : : : "memory");         // It may also have written to the buffer

    error->drive = IoInputByte(IDE_REG_STATUS);
    error->error = IoInputByte(IDE_REG_ERROR);
    if (isComplete && (error->drive & (IDE_STATUS_ERROR | IDE_STATUS_FAULT)) == 0) {
        return true;
    }
    debugSPIPrint(DEBUG_IDE_DRIVER, "UDMA failed. Controller %02X, drive %02X, error %02X\n", error->controller, error->drive, error->error);
    if (error->drive & (IDE_STATUS_BUSY | IDE_STATUS_DATA_REQUEST)) {
        resetBothDrives();
    }
    return false;
}

static bool isAligned(const void* buffer) {
    return (uint32_t)buffer % 4 == 0;
}

// For the speed test: with a message, and without PIO if it fails. Returns 0 if it worked.
static int testUDMATransfer(const int driveId, const void* buffer, const uint64_t sector, const uint32_t count, const bool isWrite) {
    HOLD_LOCK(&driveLock);
    UDMAError error;

    if (isValidDrive(driveId) == false || isHardDrive(driveId) == false || driveInfo[driveId].hasLBA == false) {
        return 1;
    }
    if (count == 0 || count > MAX_DMA_SECTORS || isAligned(buffer) == false) {
        return 1;
    }
    if (driveInfo[driveId].isUDMAEnabled == false && enableUDMA(driveId) == false) {
        printk("\nThe drive refused UDMA%u", UDMA_MODE);
        return 1;
    }
    if (transferUDMA(driveId, buffer, sector, count, isWrite, &error) == false) {
        printk("\nUDMA failed at sector %u. Controller %02X, drive %02X, error %02X", (uint32_t)sector, error.controller, error.drive, error.error);
        return 1;
    }
    return 0;
}

int BootIdeReadUDMA(const int driveId, void* buffer, const uint64_t sector, const uint32_t count) {
    return testUDMATransfer(driveId, buffer, sector, count, false);
}

int BootIdeWriteUDMA(const int driveId, const void* buffer, const uint64_t sector, const uint32_t count) {
    return testUDMATransfer(driveId, buffer, sector, count, true);
}

static uint8_t  alignedBuffer[UNALIGNED_SECTORS * IDE_SECTOR_SIZE] __attribute__((aligned(32)));

static uint32_t getMostSectors(const void* buffer) {
    return isAligned(buffer) ? MAX_DMA_SECTORS : UNALIGNED_SECTORS;
}

// If the drive can't read or write the sector itself. Trying again would take long, and not help.
static bool isBadSector(const UDMAError* error) {
    return (error->drive & IDE_STATUS_ERROR) && (error->error & (IDE_ERROR_BAD_SECTOR | IDE_ERROR_NOT_FOUND));
}

// The buffer has to be aligned
static bool tryUDMA(const int driveId, const void* buffer, const uint64_t sector, const uint32_t count, const bool isWrite) {
    DriveInfo* info = &driveInfo[driveId];
    UDMAError  error;

    for (int i = 0; i < UDMA_TRIES && info->exists; i++) {
        if (info->isUDMAEnabled || enableUDMA(driveId)) { // A reset turns it off
            if (transferUDMA(driveId, buffer, sector, count, isWrite, &error)) {
                info->udmaFailures = 0;
                return true;
            }
            if (isBadSector(&error)) {
                return false;
            }
        }
    }
    if (info->isUDMAEnabled == false) { // The drive refuses it, or was stuck in the last try too. That takes 10 seconds each time.
        info->udmaFailures = MAX_UDMA_FAILURES;
    }
    return false;
}

// Up to getMostSectors(), same for tryUDMAWrite()
static bool tryUDMARead(const int driveId, uint8_t* buffer, const uint64_t sector, const uint32_t count) {
    if (isAligned(buffer)) {
        return tryUDMA(driveId, buffer, sector, count, false);
    }
    if (tryUDMA(driveId, alignedBuffer, sector, count, false) == false) {
        return false;
    }
    memcpy(buffer, alignedBuffer, count * IDE_SECTOR_SIZE);
    return true;
}

static bool tryUDMAWrite(const int driveId, const uint8_t* buffer, const uint64_t sector, const uint32_t count) {
    if (isAligned(buffer)) {
        return tryUDMA(driveId, buffer, sector, count, true);
    }
    memcpy(alignedBuffer, buffer, count * IDE_SECTOR_SIZE);
    return tryUDMA(driveId, alignedBuffer, sector, count, true);
}

// Only if the same sectors worked with PIO. If not, the drive has a problem, and that doesn't say anything about UDMA.
static void countUDMAFailure(const int driveId) {
    if (driveInfo[driveId].udmaFailures < MAX_UDMA_FAILURES) {
        driveInfo[driveId].udmaFailures++;
    }
}

static int readOneByOne(const int driveId, uint8_t* buffer, const uint64_t sector, const uint32_t count) {
    for (uint32_t i = 0; i < count; i++) {
        const int status = BootIdeReadSectorPIO(driveId, &buffer[i * IDE_SECTOR_SIZE], sector + i, 0, IDE_SECTOR_SIZE);

        if (status != 0) {
            printk("Unable to read sector %u\n", (uint32_t)(sector + i));
            return status;
        }
    }
    return 0;
}

int BootIdeReadMultiple(const int driveId, void* buffer, const uint64_t sector, const uint32_t count) {
    HOLD_LOCK(&driveLock);
    const uint32_t most = getMostSectors(buffer);
    uint8_t*       data = buffer;
    uint32_t       done = 0;

    if (isValidDrive(driveId) == false) {
        return 1;
    }
    while (done < count) {
        const uint32_t part    = count - done < most ? count - done : most;
        const bool     useUDMA = usesUDMA(driveId);

        if (useUDMA == false || tryUDMARead(driveId, data, sector + done, part) == false) {
            const int status = readOneByOne(driveId, data, sector + done, part);

            if (status != 0) {
                return status;
            }
            if (useUDMA) {
                countUDMAFailure(driveId);
            }
        }
        data += part * IDE_SECTOR_SIZE;
        done += part;
    }
    return 0;
}

int BootIdeReadSector(const int driveId, void* buffer, const uint64_t sector, int offset, int size) {
    HOLD_LOCK(&driveLock);
    const bool useUDMA = isInitDone && isValidDrive(driveId) && usesUDMA(driveId);

    if (useUDMA && tryUDMA(driveId, alignedBuffer, sector, 1, false)) {
        memcpy(buffer, &alignedBuffer[offset], size);
        return 0;
    }

    const int status = BootIdeReadSectorPIO(driveId, buffer, sector, offset, size);
    if (useUDMA && status == 0) {
        countUDMAFailure(driveId);
    }
    return status;
}

typedef struct {
    ide_command_t command;
    bool          use48bits;
    uint32_t      sectorsPerBlock; // The drive wants the data in blocks
} WriteMethod;

static int writeOnce(const int driveId, const uint8_t* data, const uint64_t sector, uint32_t count, const WriteMethod* method) {
    const IdeRegisters registers = prepareTransfer(driveId, sector, count, method->use48bits);

    if (sendCommand(method->command, &registers)) {
        printk("\nide error %02X...\n", IoInputByte(IDE_REG_ERROR));
        return 1;
    }

    while (count > 0) {
        const uint32_t blockCount = count < method->sectorsPerBlock ? count : method->sectorsPerBlock; // The last one can be shorter

        if (writeData(data, blockCount * IDE_SECTOR_SIZE)) {
            return IDE_DATA_FAILED; // It ends the command, the drive doesn't want the other blocks
        }
        data += blockCount * IDE_SECTOR_SIZE;
        count -= blockCount;
    }
    return 0;
}

static int writeSectors(const int driveId, const void* data, const uint64_t sector, const uint32_t count, const WriteMethod* method, const uint8_t tries) {
    int triesLeft = tries > 0 ? tries : 1;
    int status    = IDE_DATA_FAILED;

    while (triesLeft > 0 && status == IDE_DATA_FAILED) {
        status = writeOnce(driveId, data, sector, count, method);
        triesLeft--;
        if (triesLeft > 0 && status == IDE_DATA_FAILED) {
            printk("\nWriting to the drive failed. %u retry left.", triesLeft);
        }
    }
    return status;
}

static int writeSectorPIO(const int driveId, const void* buffer, const uint64_t sector, uint8_t tries) {
    WriteMethod method = {IDE_CMD_WRITE, false, 1};

    if (isValidDrive(driveId) == false) {
        return 1;
    }
    if (driveInfo[driveId].exists == false) {
        return 4;
    }

    if (sector >= IDE_LBA48_START) {
        method.command   = IDE_CMD_WRITE_EXT;
        method.use48bits = true;
    }
    return writeSectors(driveId, buffer, sector, 1, &method, tries);
}

int BootIdeWriteMultiplePIO(const int driveId, const void* buffer, const uint64_t sector, uint16_t count, uint8_t tries) {
    HOLD_LOCK(&driveLock);
    const uint8_t* data   = buffer;
    WriteMethod    method = {IDE_CMD_WRITE_MULTIPLE, false, 0};

    if (isValidDrive(driveId) == false) {
        printk("\nunknown drive\n");
        return 1;
    }
    if (driveInfo[driveId].exists == false) {
        return 4;
    }
    if (count == 0 || count > 256) {
        count = 256;
    }

    method.sectorsPerBlock = driveInfo[driveId].sectorsPerBlock;
    if (method.sectorsPerBlock == 0) { // The drive can't do it
        for (uint32_t i = 0; i < count; i++) {
            const int status = writeSectorPIO(driveId, &data[i * IDE_SECTOR_SIZE], sector + i, tries);

            if (status != 0) {
                return status;
            }
        }
        return 0;
    }

    if (sector + count > IDE_LBA48_START) {
        method.command   = IDE_CMD_WRITE_MULTIPLE_EXT;
        method.use48bits = true;
    }
    return writeSectors(driveId, data, sector, count, &method, tries);
}

int BootIdeWriteMultiple(const int driveId, const void* buffer, const uint64_t sector, uint16_t count, uint8_t tries) {
    HOLD_LOCK(&driveLock);
    const uint32_t most = getMostSectors(buffer);
    const uint8_t* data = buffer;
    uint32_t       done = 0;

    if (count == 0 || count > 256) {
        count = 256;
    }
    while (done < count) {
        const uint32_t part    = count - done < most ? count - done : most;
        const bool     useUDMA = isValidDrive(driveId) && usesUDMA(driveId);

        if (useUDMA == false || tryUDMAWrite(driveId, data, sector + done, part) == false) {
            const int status = BootIdeWriteMultiplePIO(driveId, data, sector + done, part, tries); // All of them again

            if (status != 0) {
                return status;
            }
            if (useUDMA) {
                countUDMAFailure(driveId);
            }
        }
        data += part * IDE_SECTOR_SIZE;
        done += part;
    }
    return 0;
}

int BootIdeWriteSector(const int driveId, const void* buffer, const uint64_t sector, uint8_t tries) {
    return BootIdeWriteMultiple(driveId, buffer, sector, 1, tries);
}

static ide_command_t getFlushCommand(const int driveId) {
    return driveInfo[driveId].sectorCount > IDE_LBA48_START ? IDE_CMD_CACHE_FLUSH_EXT : IDE_CMD_CACHE_FLUSH;
}

// Wait until everything written so far is on the disk, not just in the drive's cache.
int BootIdeFlushCache(const int driveId) {
    HOLD_LOCK(&driveLock);
    if (isValidDrive(driveId) == false || driveInfo[driveId].exists == false) {
        return 4;
    }

    const IdeRegisters registers = selectDrive(driveId);
    if (sendCommand(getFlushCommand(driveId), &registers) == 0) {
        return 0;
    }
    // Aborted: the drive is too old to know the command. There's nothing more to do then.
    return (IoInputByte(IDE_REG_ERROR) & IDE_ERROR_ABORTED) ? 0 : 1;
}

// Returns false if the drive stays busy. Any other error doesn't matter.
static bool stopDrive(const int driveId) {
    if (waitUntilIdle() == false) { // It can be the other drive
        return false;
    }
    selectDrive(driveId);
    if (waitUntilIdle() == false) {
        return false;
    }
    IoOutputByte(IDE_REG_COMMAND, getFlushCommand(driveId));
    if (waitUntilIdle() == false) {
        return false;
    }
    IoOutputByte(IDE_REG_COMMAND, IDE_CMD_STANDBY_IMMEDIATE);
    return waitUntilIdle();
}

// Write the caches of the hard drives, park their heads and stop them.
// Errors don't matter: old or locked drives can refuse to flush, and the power goes off anyway.
void BootIdeStandby(void) {
    HOLD_LOCK(&driveLock);
    for (int i = 0; i < 2; i++) {
        if (isHardDrive(i) && stopDrive(i) == false) {
            return; // Both drives share the cable, the other one can't be used either
        }
    }
}

// S.M.A.R.T.

static int sendSMARTCommand(const int driveId, const SMARTCommand command, const uint8_t lbaLow) {
    IdeRegisters registers = selectDrive(driveId);

    registers.feature      = command;
    registers.lbaLow       = lbaLow;
    registers.lbaMid       = SMART_SIGNATURE & 0xff;
    registers.lbaHigh      = SMART_SIGNATURE >> 8;
    return sendCommand(IDE_CMD_SMART, &registers);
}

bool driveSetSMART(const int driveId, const bool isEnabled) {
    HOLD_LOCK(&driveLock);
    uint16_t identify[IDENTIFY_WORDS];

    if (sendSMARTCommand(driveId, isEnabled ? SMART_ENABLE : SMART_DISABLE, 0) || identifyDrive(driveId, identify)) {
        return false;
    }
    readSMARTState(&driveInfo[driveId], identify); // What the drive made of it
    return true;
}

int driveGetSMARTStatus(const int driveId) {
    HOLD_LOCK(&driveLock);
    uint16_t signature;

    if (sendSMARTCommand(driveId, SMART_RETURN_STATUS, 1)) {
        return -1;
    }
    wait_us_blocking(1);
    signature = IoInputByte(IDE_REG_LBA_MID);
    signature |= IoInputByte(IDE_REG_LBA_HIGH) << 8;

    if (hasError()) {
        return -1;
    }
    if (signature == SMART_SIGNATURE) {
        return 0;
    }
    if (signature == SMART_FAILURE_PREDICTED) {
        return 1;
    }
    printk("\nWeird SMART status : %04X", signature);
    return -1;
}

bool driveSMARTReadData(const int driveId, const SMARTCommand command, uint8_t* buffer) {
    HOLD_LOCK(&driveLock);
    uint8_t checksum = 0;

    if (sendSMARTCommand(driveId, command, 1) || readData(buffer, IDE_SECTOR_SIZE)) { // Some drives want the 1 for the thresholds
        return false;
    }

    // All the bytes add up to 0
    for (int i = 0; i < IDE_SECTOR_SIZE; i++) {
        checksum += buffer[i];
    }
    return checksum == 0;
}


// Vendor-specific unlock
//
// A drive locked with a password that isn't in the console's EEPROM (because the EEPROM was
// changed, lost or belongs to another console) can't be unlocked the normal way. Many drives
// keep the ATA passwords in a service area that vendor commands can read. This reads them and
// then does a normal ATA unlock and disable, as a last resort after the normal unlock failed.
//
// Western Digital and two Seagate models are supported. The command sequences are the ones
// documented by the data recovery community, rewritten here. The Seagate diagnostic terminal in
// particular is timing sensitive and has only been checked against the simulated drive, so the
// delays may need tuning on real hardware.

#define VENDOR_PASSWORD_SIZE 32 // The drives store 32 bytes, the Xbox only uses the first 20

// Where the passwords are in the WD "module 42" layout, in bytes from the start of the module
#define WD_MODULE42_MASTER_OFFSET 0x398
#define WD_MODULE42_USER_OFFSET   0x3B8

// How long to wait for a byte from the Seagate diagnostic terminal, in loops of about a microsecond
#define SG_TERMINAL_TIMEOUT 1000000

// The most a WD module or a Seagate terminal answer can be
#define VENDOR_BUFFER_SIZE 8192

typedef struct {
    uint8_t user[VENDOR_PASSWORD_SIZE];
    uint8_t master[VENDOR_PASSWORD_SIZE];
} VendorPasswords;

// Sends a command with raw register values and waits for the drive, without treating the error
// bit as a failure: vendor commands often leave it set even when they worked.
static bool vendorCommand(const int driveId, IdeRegisters registers, const ide_command_t command) {
    registers.device = (registers.device & ~IDE_DEVICE_SLAVE) | getSlaveBit(driveId);
    if (startCommand(command, &registers) == false) {
        return false;
    }
    return waitUntilIdle();
}

// Like startCommand(), but without any wait before or after: for the Seagate terminal, which
// polls the status itself and where a set error bit is a normal answer.
static void vendorRawCommand(const int driveId, IdeRegisters registers, const ide_command_t command) {
    registers.device = (registers.device & ~IDE_DEVICE_SLAVE) | getSlaveBit(driveId);
    IoOutputByte(IDE_REG_FEATURE, registers.feature);
    IoOutputByte(IDE_REG_COUNT, registers.count);
    IoOutputByte(IDE_REG_LBA_LOW, registers.lbaLow);
    IoOutputByte(IDE_REG_LBA_MID, registers.lbaMid);
    IoOutputByte(IDE_REG_LBA_HIGH, registers.lbaHigh);
    IoOutputByte(IDE_REG_DEVICE, registers.device);
    IoOutputByte(IDE_REG_COMMAND, command);
}

// Reads one burst of data, ignoring the error bit. Returns false if the drive sends nothing.
static bool vendorRead(void* buffer, const uint32_t size) {
    uint16_t* words = buffer;

    if (waitForData() == false) {
        return false;
    }
    for (uint32_t i = 0; i < size / 2; i++) {
        words[i] = IoInputWord(IDE_REG_DATA);
    }
    IoInputByte(IDE_REG_STATUS);
    return true;
}

// Writes one burst of data, ignoring the error bit.
static bool vendorWrite(const void* buffer, const uint32_t size) {
    if (waitForData() == false) {
        return false;
    }
    writeWords(buffer, size);
    return waitUntilIdle();
}

// Sends a recovered 32 bytes password with a security command.
static int sendVendorSecurity(const int driveId, const ide_command_t command, const uint8_t* password, const bool isMaster) {
    SecurityData data = {.isMaster = isMaster};

    memcpy(data.password, password, VENDOR_PASSWORD_SIZE);
    return sendSecurityCommand(driveId, command, &data);
}

// Unlocks the drive with a recovered password and then removes it. Tries the user password, then
// the master one. Each wrong try counts against the five the drive allows before it locks out.
static bool vendorAtaUnlock(const int driveId, const VendorPasswords* passwords) {
    static const bool asMaster[] = {false, true};

    for (int i = 0; i < 2; i++) {
        const uint8_t* password = asMaster[i] ? passwords->master : passwords->user;

        if (isDriveLockedOut(driveId)) {
            return false;
        }
        if (sendVendorSecurity(driveId, IDE_CMD_SECURITY_UNLOCK, password, asMaster[i]) == 0) {
            sendVendorSecurity(driveId, IDE_CMD_SECURITY_DISABLE, password, asMaster[i]);
            updateSecurityState(driveId);
            return hasDrivePassword(driveId) == false;
        }
        updateSecurityState(driveId);
    }
    return false;
}

// Western Digital "module 42" drives (WD80EB and similar): a service mode command, then a read of
// the module that holds the passwords.
static bool wdUnlockModule42(const int driveId, VendorPasswords* passwords) {
    static uint8_t     buffer[VENDOR_BUFFER_SIZE];
    const IdeRegisters enterService = {.feature = 0x57, .count = 0x44, .lbaLow = 0x43, .device = IDE_DEVICE_DEFAULT};
    IdeRegisters       readModule   = {.count = 1, .lbaHigh = 0x0F, .device = IDE_DEVICE_DEFAULT | IDE_DEVICE_LBA};

    if (vendorCommand(driveId, enterService, 0x8A) == false) {
        return false;
    }
    if (vendorCommand(driveId, readModule, 0x21) == false || vendorRead(buffer, IDE_SECTOR_SIZE) == false) {
        return false;
    }

    // Word 11, low byte: the number of sectors in the module
    const uint8_t  sectors = buffer[22];
    const uint32_t length  = sectors * IDE_SECTOR_SIZE;
    if (length < WD_MODULE42_USER_OFFSET + VENDOR_PASSWORD_SIZE || length > sizeof(buffer)) {
        return false;
    }

    readModule.count = sectors;
    if (vendorCommand(driveId, readModule, 0x21) == false || vendorRead(buffer, length) == false) {
        return false;
    }

    memcpy(passwords->master, buffer + WD_MODULE42_MASTER_OFFSET, VENDOR_PASSWORD_SIZE);
    memcpy(passwords->user, buffer + WD_MODULE42_USER_OFFSET, VENDOR_PASSWORD_SIZE);
    return true;
}

// Newer Western Digital drives (ROYL firmware): enable vendor commands, then read module 02 over
// the SMART command, which holds a password record.
static bool wdUnlockRoyl(const int driveId, VendorPasswords* passwords) {
    static uint8_t     buffer[VENDOR_BUFFER_SIZE];
    uint8_t            seek[IDE_SECTOR_SIZE] = {0x0B, 0x00, 0x04, 0x00, 0x02};
    const IdeRegisters enableVsc             = {.feature = 0x45, .count = 0x0B, .lbaMid = 0x44, .lbaHigh = 0x57, .device = IDE_DEVICE_DEFAULT};
    const IdeRegisters disableVsc            = {.feature = 0x44, .count = 0x0B, .lbaMid = 0x44, .lbaHigh = 0x57, .device = IDE_DEVICE_DEFAULT};
    const IdeRegisters seekModule            = {.feature = 0xD6, .count = 1, .lbaLow = 0xBE, .lbaMid = 0x4F, .lbaHigh = 0xC2, .device = IDE_DEVICE_DEFAULT};
    IdeRegisters       readModule            = {.feature = 0xD5, .count = 1, .lbaLow = 0xBF, .lbaMid = 0x4F, .lbaHigh = 0xC2, .device = IDE_DEVICE_DEFAULT};
    uint32_t           sectorIndex           = 5;    // Word that holds the module length
    uint32_t           recordIndex           = 0x3D; // Word that points at the password record

    if (vendorCommand(driveId, enableVsc, 0x80) == false) {
        return false;
    }
    if (vendorCommand(driveId, seekModule, 0xB0) == false || vendorWrite(seek, sizeof(seek)) == false) {
        return false;
    }
    if (vendorCommand(driveId, readModule, 0xB0) == false || vendorRead(buffer, IDE_SECTOR_SIZE) == false) {
        return false;
    }

    if (memcmp(buffer, "ROYL", 4) != 0) {
        // Some 2005-ish drives have the record in another place
        if (memcmp(buffer + 0x8C, "WD-", 3) != 0) {
            return false; // Not a layout we know. The caller tries module 42 instead.
        }
        sectorIndex = 11;
        recordIndex = 0x31;
    }

    const uint8_t  sectors = ((const uint16_t*)buffer)[sectorIndex] - 1;
    const uint32_t length  = sectors * IDE_SECTOR_SIZE;
    if (length == 0 || IDE_SECTOR_SIZE + length > sizeof(buffer)) {
        return false;
    }

    readModule.count = sectors;
    if (vendorCommand(driveId, readModule, 0xB0) == false || vendorRead(buffer + IDE_SECTOR_SIZE, length) == false) {
        return false;
    }
    vendorCommand(driveId, disableVsc, 0x80);

    // The record points to the passwords. Checked here, unlike in the tools this comes from.
    const uint16_t record = ((const uint16_t*)buffer)[recordIndex];
    if ((uint32_t)record + 4 + 2 * VENDOR_PASSWORD_SIZE > IDE_SECTOR_SIZE + length) {
        return false;
    }
    memcpy(passwords->user, buffer + record + 4, VENDOR_PASSWORD_SIZE);
    memcpy(passwords->master, buffer + record + 4 + VENDOR_PASSWORD_SIZE, VENDOR_PASSWORD_SIZE);
    return true;
}

static bool wdRecover(const int driveId, VendorPasswords* passwords) {
    if (memcmp(driveInfo[driveId].model, "WDC WD80EB", 10) == 0) {
        return wdUnlockModule42(driveId, passwords);
    }
    return wdUnlockRoyl(driveId, passwords) || wdUnlockModule42(driveId, passwords);
}

// One hex digit, or 0 for anything else
static uint8_t hexDigit(const char c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return 0;
}

// Turns the hex dump the Seagate terminal prints into up to 32 bytes. Spaces and carriage returns
// separate values, a line feed skips the address column at the start of the next line.
static void sgParseHex(const char* text, uint32_t offset, const uint32_t length, uint8_t* out) {
    uint32_t n = 0;

    for (uint32_t i = offset; i < offset + length && n < VENDOR_PASSWORD_SIZE;) {
        const char c = text[i];

        if (c == '\0') {
            break; // The end of the terminal's answer
        } else if (c == ' ' || c == '\r') {
            i++;
        } else if (c == '\n') {
            i += 8;
        } else {
            out[n++] = (hexDigit(text[i]) << 4) | hexDigit(text[i + 1]);
            i += 2;
        }
    }
}

// Waits until the drive has a byte of terminal output ready.
static bool sgWaitReadable(const uint32_t timeoutUs) {
    for (uint32_t left = timeoutUs; left > 0; left--) {
        const uint8_t status = IoInputByte(IDE_REG_STATUS_2); // The alt status doesn't disturb anything

        if ((status & IDE_STATUS_BUSY) == 0 && (status & 0x40)) { // Ready, with a byte
            return true;
        }
        wait_us_blocking(1);
    }
    return false;
}

// Enters the Seagate diagnostic mode (".DiaG")
static bool sgEnterDiagnostics(const int driveId) {
    const IdeRegisters enter = {.count = 0x44, .lbaLow = 0x69, .lbaMid = 0x61, .lbaHigh = 0x47, .device = IDE_DEVICE_DEFAULT | IDE_DEVICE_LBA};

    vendorRawCommand(driveId, enter, 0xFE);
    wait_us_blocking(10000);
    return sgWaitReadable(SG_TERMINAL_TIMEOUT) || true; // The first answer is slow; carry on either way
}

// Sends one byte to the diagnostic terminal
static bool sgSendByte(const int driveId, const uint8_t value) {
    const IdeRegisters send = {.count = 1, .lbaHigh = value, .device = IDE_DEVICE_DEFAULT | IDE_DEVICE_LBA};

    vendorRawCommand(driveId, send, 0xFE);
    wait_us_blocking(10000);
    return sgWaitReadable(SG_TERMINAL_TIMEOUT);
}

// Sends a whole command to the terminal. Returns false if the drive reports an error.
static bool sgSendCommand(const int driveId, const char* command) {
    for (; *command != '\0'; command++) {
        if (sgSendByte(driveId, (uint8_t)*command) == false) {
            return false;
        }
        if (IoInputByte(IDE_REG_STATUS) & IDE_STATUS_ERROR) {
            return false;
        }
        wait_us_blocking(10000);
    }
    wait_us_blocking(10000);
    return true;
}

// Reads the terminal's answer into buffer, up to expectedLength bytes (0 for as much as it sends).
static void sgReadResponse(const int driveId, char* buffer, const uint32_t expectedLength, const uint32_t timeoutUs) {
    const IdeRegisters read  = {.count = 1, .device = IDE_DEVICE_DEFAULT | IDE_DEVICE_LBA};
    uint32_t           got   = 0;
    int                empty = 0;

    while (empty < 10 && (expectedLength == 0 || got < expectedLength) && got < VENDOR_BUFFER_SIZE - 1) {
        vendorRawCommand(driveId, read, 0xFF);
        wait_us_blocking(1000);
        if (sgWaitReadable(timeoutUs) == false) {
            empty++;
            continue;
        }
        if (IoInputByte(IDE_REG_COUNT) & 0x01) { // The drive has no more to send
            break;
        }
        buffer[got++] = IoInputByte(IDE_REG_LBA_MID);
        empty         = 0;
    }
    buffer[got] = '\0';
}

// Sends a command and reads its echo and then its answer, as the terminal expects.
static void sgExec(const int driveId, const char* command, char* buffer, const uint32_t expectedLength) {
    sgSendCommand(driveId, command);
    sgReadResponse(driveId, buffer, strlen(command), SG_TERMINAL_TIMEOUT);
    sgSendCommand(driveId, "\r");
    sgReadResponse(driveId, buffer, expectedLength, SG_TERMINAL_TIMEOUT);
}

// Returns true if every byte is the same, i.e. the password didn't really come through.
static bool isAllSame(const uint8_t* data, const uint32_t size) {
    for (uint32_t i = 1; i < size; i++) {
        if (data[i] != data[0]) {
            return false;
        }
    }
    return true;
}

// Seagate ST310014A and ST310211A: open the diagnostic terminal, read the sector that holds the
// passwords and parse them out of its hex dump.
static bool sgRecover(const int driveId, VendorPasswords* passwords) {
    static char buffer[VENDOR_BUFFER_SIZE];
    char        discard[64];
    uint32_t    masterOffset, userOffset;

    memset(buffer, 0, sizeof(buffer));

    if (sgEnterDiagnostics(driveId) == false) {
        return false;
    }
    sgSendCommand(driveId, "\x1a"); // Ctrl-Z opens the terminal
    sgReadResponse(driveId, discard, 20, SG_TERMINAL_TIMEOUT);

    if (memcmp(driveInfo[driveId].model, "ST310014A", 9) == 0) {
        sgExec(driveId, "/2", discard, 4);      // Diagnostic command level 2
        sgExec(driveId, "S006b", discard, 4);   // Seek to track 6Bh
        sgExec(driveId, "R20,01", discard, 4);  // Read sector 20h into a buffer
        sgExec(driveId, "C0,570", discard, 4);  // Copy it to buffer 570h
        sgExec(driveId, "B570", buffer, 0x5EA); // Print buffer 570h
        masterOffset = 0xA8;
        userOffset   = 0xF8;
    } else {
        sgExec(driveId, "GFFFFFFF3", discard, 4);
        sgExec(driveId, "/2", discard, 4);
        sgExec(driveId, "B0,0", buffer, 0x5E2);
        masterOffset = 0xA0;
        userOffset   = 0xF0;
    }

    sgSendCommand(driveId, "\x03"); // Ctrl-C resets the drive
    sgReadResponse(driveId, discard, 0x29, SG_TERMINAL_TIMEOUT);
    wait_us_blocking(100000);
    resetBothDrives();

    sgParseHex(buffer, masterOffset, 0x50, passwords->master);
    sgParseHex(buffer, userOffset, 0x50, passwords->user);
    return isAllSame(passwords->user, VENDOR_PASSWORD_SIZE) == false;
}

// Returns true if the drive's model is one we can try a vendor unlock on.
bool BootIdeCanVendorUnlock(const int driveId) {
    const uint8_t* model = driveInfo[driveId].model;

    return isValidDrive(driveId) && isHardDrive(driveId) &&
           (memcmp(model, "WDC ", 4) == 0 || memcmp(model, "ST310014A", 9) == 0 || memcmp(model, "ST310211A", 9) == 0);
}

bool BootIdeVendorUnlock(const int driveId) {
    HOLD_LOCK(&driveLock);
    VendorPasswords passwords;
    bool            recovered = false;

    if (BootIdeCanVendorUnlock(driveId) == false || isDriveLocked(driveId) == false) {
        return false;
    }
    memset(&passwords, 0, sizeof(passwords));

    IoOutputByte(IDE_REG_CONTROL, IDE_CONTROL_NO_INTERRUPTS); // Nothing else may touch the drive now

    if (memcmp(driveInfo[driveId].model, "WDC ", 4) == 0) {
        recovered = wdRecover(driveId, &passwords);
        resetBothDrives(); // Leave service mode and talk to the drive normally again
    } else {
        recovered = sgRecover(driveId, &passwords); // Resets the drives itself
    }

    if (recovered == false) {
        return false;
    }
    return vendorAtaUnlock(driveId, &passwords);
}
