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
#include "consts.h"
#include "ioports.h"
#include "lib/cromwell/cromString.h"
#include "lib/time/timeManagement.h"
#include "pci.h"
#include "string.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/modchip/BootLPCMod.h"

////////////////////////////////////
// IDE types and constants
#define IDE_SECTOR_SIZE   0x200
#define ATAPI_SECTOR_SIZE 2048
#define ATAPI_PACKET_SIZE 12
#define IDE_BASE1         (0x1F0u) /* primary controller */
#define IDE_BUS_MASTER    (0xff60u)

#define IDE_REG_EXTENDED_OFFSET (0x200u)

#define IDE_REG_DATA(base)          ((base) + 0u) /* word register */
#define IDE_REG_ERROR(base)         ((base) + 1u) // Error register (read-only)
#define IDE_REG_FEATURE(base)       ((base) + 1u) // Features register (write-only)
#define IDE_REG_SECTOR_COUNT(base)  ((base) + 2u) // Sector Count register (read-write)
#define IDE_REG_SECTOR_NUMBER(base) ((base) + 3u) // LBA Low register (read-write)
#define IDE_REG_CYLINDER_LSB(base)  ((base) + 4u) // LBA Mid register (read-write)
#define IDE_REG_LBA_MID(base)       ((base) + 4u) // Same as above but easier to remember
#define IDE_REG_CYLINDER_MSB(base)  ((base) + 5u) // LBA High register (read-write)
#define IDE_REG_LBA_HIGH(base)      ((base) + 5u) // Same as above but easier to remember
#define IDE_REG_DRIVEHEAD(base)     ((base) + 6u) // Device control register (read-write)
#define IDE_REG_STATUS(base)        ((base) + 7u) // Status register (read-only)
#define IDE_REG_COMMAND(base)       ((base) + 7u) // Command Register(write-only)
#define IDE_REG_CONTROL(base)       ((base) + IDE_REG_EXTENDED_OFFSET + 6u)

/*
Normal command input(sending to ATA device) must send the following registers:
      -Features
      -Sector Count
      -LBA Low
      -LBA Mid
      -LBA High
      -Device
      -Command

Command register must be the last one to be sent for the command to execute. It's then a good practice
to send all the necessary registers in the same order as presented above.


Normal command output(receiving from ATA device) will require a read on the following registers
    -Error
    -Sector Count
    -LBA Low
    -LBA Mid
    -LBA High
    -Device
    -Status
*/

typedef struct {
    uint8_t  m_bCountSector;
    uint8_t  m_bSector;
    uint16_t m_wCylinder;
    uint8_t  m_bDrivehead;

    /* 48-bit LBA */
    uint8_t  m_bCountSectorExt;
    uint8_t  m_bSectorExt;
    uint16_t m_wCylinderExt;

#define IDE_DH_DEFAULT  (0xA0)
#define IDE_DH_HEAD(x)  ((x) & 0x0F)
#define IDE_DH_MASTER   (0x00)
#define IDE_DH_SLAVE    (0x10)
#define IDE_DH_DRIVE(x) ((((x) & 1) != 0) ? IDE_DH_SLAVE : IDE_DH_MASTER)
#define IDE_DH_LBA      (0x40)
#define IDE_DH_CHS      (0x00)

} tsIdeCommandParams;

// How long a drive can take to write its cache or to stop, before the power is cut anyway
#define IDE_STANDBY_TIMEOUT_TICKS (10 * 3579545u)

// How long a drive can be busy: it may have to spin up first, which can take up to 31 seconds
#define IDE_BUSY_TIMEOUT_TICKS (31 * 3579545u)

// How many times a DVD drive can ask for attention
#define ATAPI_ATTENTION_TRIES 5

// The first sector that needs 48 bits
#define IDE_LBA48_START 0x10000000

// Words of the answer to IDENTIFY
#define IDE_IDENTIFY_WORDS (IDE_SECTOR_SIZE / 2)

// Goes in the cylinder registers of every SMART command, and comes back if the drive is fine.
#define SMART_SIGNATURE         0xC24F
#define SMART_FAILURE_PREDICTED 0x2CF4
#define SMART_RETURN_STATUS     0xDA

tsHarddiskInfo tsaHarddiskInfo[2];

///////////////////////////////////////////////////////////////////////////////////////////////////
// Helper routines
//
/* -------------------------------------------------------------------------------- */

// Returns -1 if there's no drive, or if it stopped answering
static int     BootIdeWaitNotBusy(uint32_t uIoBase) {
    const uint32_t start = IoInputDword(0x8008); // Counts at 3.58 MHz
    uint8_t        b     = 0x80;                 // Start being busy
    while ((b & 0x80) && !(b & 0x08)) {          // Device is not ready until bit7(BSY) is cleared and bit3(DRQ) is set.
        b = IoInputByte(IDE_REG_STATUS(uIoBase));
        if (b == 0 || (b & 0x20)) { // No device
            return -1;
        }
        if ((b & 0x80) && IoInputDword(0x8008) - start > IDE_BUSY_TIMEOUT_TICKS) {
            debugSPIPrint(DEBUG_IDE_DRIVER, "The drive stays busy, giving up.\n");
            return -1;
        }
    }
    return b & 0x01; // bit0 == ERR
}

/* -------------------------------------------------------------------------------- */

static int BootIdeWaitDataReady(uint32_t uIoBase) {
    int i = 0x800000;

    // Assuming that the while assertion, i decrementing and if condition assertion all
    // take only a single cycle per operation(very unlikely), it would take around 34ms
    // for i to reach 0 with a CPU running at 733MHz. So no need for extra smalldelay here.
    // Since our program is single-threaded anyway, there's not much harm in polling the
    // HDD's STATUS register until the necessary state is reached.
    do {
        if (((IoInputByte(IDE_REG_STATUS(uIoBase)) & 0x88) == 0x08)) { // DRQ bit raised and BSY bit cleared.
            if (IoInputByte(IDE_REG_STATUS(uIoBase)) & 0x01) {
                debugSPIPrint(DEBUG_IDE_DRIVER, "Error bit raised.\n");
                return 2; // ERR bit raised, return 2.
            }
            return 0; // Everything good, move on.
        }
        i--;
    } while (i != 0);

    if (IoInputByte(IDE_REG_STATUS(uIoBase)) & 0x01) {
        debugSPIPrint(DEBUG_IDE_DRIVER, "Error bit raised after timed out.\n");
        return 2; // ERR bit raised.
    }
    debugSPIPrint(DEBUG_IDE_DRIVER, "Timeout error.\n");
    return 1; // Timeout error.
}

/* -------------------------------------------------------------------------------- */

static int BootIdeIssueAtaCommand(uint32_t uIoBase, ide_command_t command, const tsIdeCommandParams* params) {
    int n = BootIdeWaitNotBusy(uIoBase);

    if (n == -1) { // as our command may be being used to clear the error, not a good policy to check too closely!
        debugSPIPrint(DEBUG_IDE_DRIVER, "Error on BootIdeIssueAtaCommand wait 1: ret=%d, error %02X\n", n, IoInputByte(IDE_REG_ERROR(uIoBase)));
        return n;
    }

    /* 48-bit LBA */
    /* this won't hurt for non 48-bit LBA commands since we re-write these registers below */
    IoOutputByte(IDE_REG_SECTOR_COUNT(uIoBase), params->m_bCountSectorExt);
    IoOutputByte(IDE_REG_SECTOR_NUMBER(uIoBase), params->m_bSectorExt);
    IoOutputByte(IDE_REG_CYLINDER_LSB(uIoBase), params->m_wCylinderExt & 0xFF);
    IoOutputByte(IDE_REG_CYLINDER_MSB(uIoBase), (params->m_wCylinderExt >> 8));
    /* End 48-bit LBA */

    IoOutputByte(IDE_REG_SECTOR_COUNT(uIoBase), params->m_bCountSector);     // Sector count reg
    IoOutputByte(IDE_REG_SECTOR_NUMBER(uIoBase), params->m_bSector);         // LBA LOW
    IoOutputByte(IDE_REG_CYLINDER_LSB(uIoBase), params->m_wCylinder & 0xFF); // LBA MID
    IoOutputByte(IDE_REG_CYLINDER_MSB(uIoBase), (params->m_wCylinder >> 8)); // LBA HIGH
    IoOutputByte(IDE_REG_DRIVEHEAD(uIoBase), params->m_bDrivehead);          // DEVICE REG

    IoOutputByte(IDE_REG_COMMAND(uIoBase), command); // COMMAND REG

    n = BootIdeWaitNotBusy(uIoBase);
    if (n) {
        debugSPIPrint(DEBUG_IDE_DRIVER, "Error on BootIdeIssueAtaCommand wait 2: ret=%d, error %02X\n", n, IoInputByte(IDE_REG_ERROR(uIoBase)));
        return n;
    }

    return 0;
}

/* -------------------------------------------------------------------------------- */

static int BootIdeReadData(uint32_t uIoBase, void* buf, size_t size) {
    uint16_t* ptr = (uint16_t*)buf;
    if (BootIdeWaitDataReady(uIoBase)) {
        debugSPIPrint(DEBUG_IDE_DRIVER, "Data not ready..\n");
        return 1;
    }

    while (size > 1) {
        *ptr++ = IoInputWord(IDE_REG_DATA(uIoBase));
        size -= 2;
    }


    IoInputByte(IDE_REG_STATUS(uIoBase));
    if (IoInputByte(IDE_REG_STATUS(uIoBase)) & 0x01) {
        debugSPIPrint(DEBUG_IDE_DRIVER, "Ended with an error.\n");
        return 2;
    }
    return 0;
}

/* -------------------------------------------------------------------------------- */

// issues a block of data ATA-style

static int BootIdeWriteData(uint32_t uIoBase, const void* buf, uint32_t size) {
    const uint16_t* ptr = buf;
    int             n;

    BootIdeWaitDataReady(uIoBase);

    while (size > 1) {
        IoOutputWord(IDE_REG_DATA(uIoBase), *ptr);
        size -= 2;
        ptr++;
    }

    n = BootIdeWaitNotBusy(uIoBase);
    if (n) {
        debugSPIPrint(DEBUG_IDE_DRIVER, "Waiting for good status reg returned error : %d\n", n);
        return n;
    }

    if (IoInputByte(IDE_REG_STATUS(uIoBase)) & 0x01) {
        // ERR flag raised
        return 2;
    }

    return 0;
}

/* -------------------------------------------------------------------------------- */

static int BootIdeWriteAtapiData(uint32_t uIoBase, void* buf, size_t size) {
    uint16_t* ptr = (uint16_t*)buf;
    int       n;

    BootIdeWaitDataReady(uIoBase);
    wait_us_blocking(1);

    IoInputByte(IDE_REG_CYLINDER_LSB(uIoBase));
    IoInputByte(IDE_REG_CYLINDER_MSB(uIoBase));

    n = IoInputByte(IDE_REG_STATUS(uIoBase));
    if (n & 1) { // error
        return 1;
    }

    while (size > 1) {
        IoOutputWord(IDE_REG_DATA(uIoBase), *ptr);
        size -= 2;
        ptr++;
    }

    n = IoInputByte(IDE_REG_STATUS(uIoBase));
    if (n & 1) { // error
        return 1;
    }

    wait_us_blocking(1);

    n = BootIdeWaitNotBusy(uIoBase);
    if (n) {
        debugSPIPrint(DEBUG_IDE_DRIVER, "Waiting for good status reg returned error : %d\n", n);
        return n;
    }
    wait_us_blocking(1);

    if (IoInputByte(IDE_REG_STATUS(uIoBase)) & 0x01) {
        return 2;
    }

    return 0;
}

/* -------------------------------------------------------------------------------- */

// Parameters of a command that isn't about a sector
static tsIdeCommandParams getCommandParams(const int nDriveIndex) {
    const tsIdeCommandParams params = {
        .m_bCountSector = 1,
        .m_bDrivehead   = IDE_DH_DEFAULT | IDE_DH_HEAD(0) | IDE_DH_CHS | IDE_DH_DRIVE(nDriveIndex),
    };
    return params;
}

// The next commands are for that drive. Returns the parameters to start with.
static tsIdeCommandParams selectDrive(const int nDriveIndex) {
    const tsIdeCommandParams params = getCommandParams(nDriveIndex);

    IoOutputByte(IDE_REG_DRIVEHEAD(tsaHarddiskInfo[nDriveIndex].m_fwPortBase), params.m_bDrivehead);
    return params;
}

// Get the answer to IDENTIFY. Returns 0 if it's there.
static int readIdentifyData(uint32_t uIoBase, uint16_t* drive_info) {
    BootIdeWaitDataReady(uIoBase);
    return BootIdeReadData(uIoBase, drive_info, IDE_SECTOR_SIZE);
}

static int identifyDrive(uint32_t uIoBase, const tsIdeCommandParams* params, uint16_t* drive_info) {
    if (BootIdeIssueAtaCommand(uIoBase, IDE_CMD_IDENTIFY, params)) {
        return 1;
    }
    return readIdentifyData(uIoBase, drive_info);
}

/* -------------------------------------------------------------------------------- */

static int BootIdeIssueAtapiPacketCommandAndPacket(const int nDriveIndex, uint8_t* pAtapiCommandPacket12Bytes) {
    const uint32_t     uIoBase = tsaHarddiskInfo[nDriveIndex].m_fwPortBase;
    tsIdeCommandParams tsicp   = selectDrive(nDriveIndex);

    tsicp.m_wCylinder          = ATAPI_SECTOR_SIZE;
    if (BootIdeIssueAtaCommand(uIoBase, IDE_CMD_ATAPI_PACKET, &tsicp)) { // Waits until it's ready
        return 1;
    }

    if (BootIdeWaitNotBusy(uIoBase)) {
        return 1;
    }

    if (BootIdeWriteAtapiData(uIoBase, pAtapiCommandPacket12Bytes, ATAPI_PACKET_SIZE)) {
        return 1;
    }

    if (pAtapiCommandPacket12Bytes[0] != 0x1e) {
        if (BootIdeWaitDataReady(uIoBase)) {
            return 1;
        }
    }
    return 0;
}

// Size of the answer to a packet
static int getAtapiLength(uint32_t uIoBase) {
    const int low = IoInputByte(IDE_REG_CYLINDER_LSB(uIoBase));
    return low | (IoInputByte(IDE_REG_CYLINDER_MSB(uIoBase)) << 8);
}

/////////////////////////////////////////////////
// BootIdeAtapiAdditionalSenseCode
//
// returns the ATAPI extra error info block

static int BootIdeAtapiAdditionalSenseCode(const int nDriveIndex, uint8_t* pba, int nLengthMaxReturn) {
    const uint32_t uIoBase                   = tsaHarddiskInfo[nDriveIndex].m_fwPortBase;
    uint8_t        packet[ATAPI_PACKET_SIZE] = {0x03, 0, 0, 0, 0xfe}; // REQUEST SENSE
    int            nReturn;

    if (!tsaHarddiskInfo[nDriveIndex].m_fDriveExists) {
        return 4;
    }

    if (BootIdeIssueAtapiPacketCommandAndPacket(nDriveIndex, packet)) {
        return 1;
    }

    nReturn = getAtapiLength(uIoBase);
    if (nReturn > nLengthMaxReturn) {
        nReturn = nLengthMaxReturn;
    }
    BootIdeReadData(uIoBase, pba, nReturn);

    return nReturn;
}

/* -------------------------------------------------------------------------------- */


// Word 76: SATA capabilities, unused on IDE drives.
static bool isSATADrive(const uint16_t* drive_info) {
    return drive_info[76] != 0x0000 && drive_info[76] != 0xffff;
}

// Number of conductors of the IDE cable according to one drive: 40, 80 or 0 if the drive can't tell.
static uint8_t getCableConductors(const uint16_t* drive_info) {
    // Word 93: bits 15:14 = 01 means the word is valid, bit 13 = 1 means 80-conductor cable detected.
    if ((drive_info[93] & 0xe000) == 0x6000) {
        return 80;
    }
    // A SATA drive behind an adapter isn't connected to the IDE cable, so it can't know that it has 40 conductors.
    if ((drive_info[93] & 0xe000) == 0x4000 && !isSATADrive(drive_info)) {
        return 40;
    }
    return 0;
}

// Word 106: bits 15:14 = 01 means the word is valid. Drives that don't have it use 512 bytes sectors.
static void readSectorSizes(tsHarddiskInfo* info, const uint16_t* drive_info) {
    const uint16_t sizeInfo     = drive_info[106];
    const bool     isValid      = (sizeInfo & 0xc000) == 0x4000;

    info->m_dwLogicalSectorSize = 512;
    if (isValid && (sizeInfo & (1 << 12))) { // Logical sectors longer than 512 bytes, words 117-118 have the size in words
        info->m_dwLogicalSectorSize = (drive_info[117] | ((uint32_t)drive_info[118] << 16)) * 2;
    }

    info->m_dwPhysicalSectorSize = info->m_dwLogicalSectorSize;
    if (isValid && (sizeInfo & (1 << 13))) { // 2^(bits 3:0) logical sectors per physical sector
        info->m_dwPhysicalSectorSize <<= sizeInfo & 0x000f;
    }
}

// Both drives share the cable. If they disagree, trust the one that detected 80 conductors, like Linux does.
static uint8_t getSharedCableConductors(uint8_t master, uint8_t slave) {
    return master > slave ? master : slave;
}

static void readSecurityState(tsHarddiskInfo* info, const uint16_t* drive_info) {
    info->m_securitySettings  = drive_info[128];
    info->m_masterPassSupport = drive_info[92];
}

static void readSMARTState(tsHarddiskInfo* info, const uint16_t* drive_info) {
    info->m_fHasSMARTcapabilities = drive_info[82] & 0x0001;
    if (info->m_fHasSMARTcapabilities) {
        // Is S.M.A.R.T. enabled?
        info->m_fSMARTEnabled          = drive_info[85] & 0x0001;
        // Bit0 : Support Error Logging.
        // Bit1 : Support S.M.A.R.T. Self-tests.
        info->m_SMARTFeaturesSupported = drive_info[84] & 0x0003;
    }
}

static void readDriveInfo(tsHarddiskInfo* info, const uint16_t* drive_info) {
    info->m_wCountHeads           = drive_info[3];
    info->m_wCountCylinders       = drive_info[1];
    info->m_wCountSectorsPerTrack = drive_info[6];
    info->m_wAtaRevisionSupported = drive_info[88];
    info->m_bLbaMode              = (drive_info[49] & 0x200) ? IDE_DH_LBA : IDE_DH_CHS;
    readSectorSizes(info, drive_info);
    info->m_fSATA            = isSATADrive(drive_info);
    info->m_bCableConductors = getCableConductors(drive_info);
    info->m_fCanUnload       = (drive_info[84] & 0xe000) == 0x6000; // Bit 13, if bits 14 and 15 say that the word is valid
    debugSPIPrint(DEBUG_IDE_DRIVER, "Cable detection: word 93=%04X, word 76=%04X, conductors=%u\n", drive_info[93], drive_info[76], info->m_bCableConductors);

    /* 48-bit LBA - we should check bits 83 AND 86 to check both
     * supported AND enabled  - however, some drives do not set
     * Bit 83. Bit 86 seems to be the accepted way to detect whether
     * 48-bit LBA is available. */
    if (drive_info[86] & (1 << 10)) {
        info->m_dwCountSectorsTotal = *((const uint64_t*)&drive_info[100]);
    } else {
        info->m_dwCountSectorsTotal = *((const uint32_t*)&drive_info[60]);
    }

    info->s_length = copy_swap_trim(info->m_szSerial, (uint8_t*)&drive_info[10], 20);
    info->m_length = copy_swap_trim(info->m_szIdentityModelNumber, (uint8_t*)&drive_info[27], 40);
    copy_swap_trim(info->m_szFirmware, (uint8_t*)&drive_info[23], 8);
}

static void printDriveInfo(const int nIndexDrive) {
    const tsHarddiskInfo* info              = &tsaHarddiskInfo[nIndexDrive];
    const uint32_t        driveCapacity1024 = ((info->m_dwCountSectorsTotal / 1000) * 512) / 1000;

    (void)driveCapacity1024; // Without the debug messages

    debugSPIPrint(DEBUG_IDE_DRIVER, "hd%c: %s\n", nIndexDrive + 'a', info->m_fAtapi ? "ATAPI" : "HDD");
    debugSPIPrint(DEBUG_IDE_DRIVER, "    %s\n", info->m_szIdentityModelNumber);
    debugSPIPrint(DEBUG_IDE_DRIVER, "    %s\n", info->m_szSerial);
    debugSPIPrint(DEBUG_IDE_DRIVER, "    %s\n", info->m_szFirmware);
    debugSPIPrint(DEBUG_IDE_DRIVER, "    %u.%uGB\n", driveCapacity1024 / 1000, driveCapacity1024 % 1000);
}

// Find out if there's a drive, and if it's a hard drive or ATAPI. Returns 0 if its IDENTIFY data is ready to be read.
static int detectDrive(const int nIndexDrive) {
    tsHarddiskInfo*          info    = &tsaHarddiskInfo[nIndexDrive];
    const uint32_t           uIoBase = info->m_fwPortBase;
    const tsIdeCommandParams tsicp   = getCommandParams(nIndexDrive);
    const int                n       = BootIdeIssueAtaCommand(uIoBase, IDE_CMD_IDENTIFY, &tsicp);

    if (n == -1) {
        debugSPIPrint(DEBUG_IDE_DRIVER, "No device at %s position. Halting init.\n", nIndexDrive ? "slave" : "master");
        return 1;
    }
    if (n == 0) {
        debugSPIPrint(DEBUG_IDE_DRIVER, "Drive is not ATAPI, so IDE.\n");
        return 0;
    }

    // ATAPI drives refuse the command, and leave a signature
    const uint8_t cl = IoInputByte(IDE_REG_LBA_MID(uIoBase));
    const uint8_t ch = IoInputByte(IDE_REG_LBA_HIGH(uIoBase));
    if (!(cl == 0x14 && ch == 0xEB) && !(cl == 0x69 && ch == 0x96)) {
        debugSPIPrint(DEBUG_IDE_DRIVER, "Unknown device at %s position. Halting init.\n", nIndexDrive ? "slave" : "master");
        return 1;
    }
    if (BootIdeIssueAtaCommand(uIoBase, IDE_CMD_PACKET_IDENTIFY, &tsicp)) {
        debugSPIPrint(DEBUG_IDE_DRIVER, "ATAPI IDENTIFY command returned error. Drive not detected. Halting!\n");
        return 1;
    }
    info->m_fAtapi = true;
    debugSPIPrint(DEBUG_IDE_DRIVER, "Succesfully identified ATAPI device.\n");
    return 0;
}

// this is the only way to clear the ATAPI ''I have been reset'' error indication
static void clearAtapiReset(const int nIndexDrive) {
    uint8_t ba[128];

    ba[2] = 0x06; // Ask again if the answer can't be read
    for (int i = 0; i < ATAPI_ATTENTION_TRIES && ba[2] == 0x06; i++) {
        // while bitching that it 'needs attention', give it REQUEST SENSE
        if (BootIdeAtapiAdditionalSenseCode(nIndexDrive, ba, sizeof(ba)) < 12) {
            break;
        }
    }
}

static void unlockDrive(const int nIndexDrive) {
    uint8_t userPassword[20];

    memset(userPassword, 0, sizeof(userPassword));
    CalculateDrivePassword(nIndexDrive, userPassword, (uint8_t*)&eeprom);
    debugSPIPrint(DEBUG_IDE_DRIVER, "Drive requires SECURITY_UNLOCK\n");
    debugSPIPrint(DEBUG_IDE_DRIVER, "Calculated password: %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X\n",
                  userPassword[0], userPassword[1], userPassword[2], userPassword[3], userPassword[4], userPassword[5], userPassword[6], userPassword[7],
                  userPassword[8], userPassword[9], userPassword[10], userPassword[11], userPassword[12], userPassword[13], userPassword[14], userPassword[15],
                  userPassword[16], userPassword[17], userPassword[18], userPassword[19]);
    HDD_SECURITY_SendATACommand(nIndexDrive, IDE_CMD_SECURITY_UNLOCK, (char*)userPassword, false);
}

static int BootIdeSetTransferMode(const int nIndexDrive, const int nMode) {
    const uint32_t     uIoBase = tsaHarddiskInfo[nIndexDrive].m_fwPortBase;
    tsIdeCommandParams tsicp   = selectDrive(nIndexDrive);

    IoOutputByte(IDE_BUS_MASTER + 2, 0x62); // DMA possible for both drives

    IoOutputByte(IDE_REG_CONTROL(uIoBase), 0x08); // enable interrupt
    IoOutputByte(IDE_REG_FEATURE(uIoBase), 0x01); // enable DMA

    if (BootIdeWaitNotBusy(uIoBase)) {
        printk("\nBootIdeSetTransferMode:Drive %d: Not Ready\n", nIndexDrive);
        return 1;
    }

    tsicp.m_bCountSector = nMode;
    IoOutputByte(IDE_REG_FEATURE(uIoBase), 3); // set transfer mode subcmd
    return BootIdeIssueAtaCommand(uIoBase, IDE_CMD_SET_FEATURES, &tsicp);
}

// Select the fastest of PIO modes 0 and 1 that the drive can do. minPIOcycle is in ns.
static void setPIOMode(const int nIndexDrive, uint32_t minPIOcycle) {
    // Bit3 must be set to 1(0x08) in the transfer mode. Bits 2 to 0 select the PIO mode.
    // PCI register 0x58 has the timings of the controller, a byte for each of 4 drives:
    //     Mode 0: active pulse width = 330ns, minimum recovery time = 270ns. Total cycle time = 600ns.
    //     Mode 1: active pulse width = 210ns, minimum recovery time = 180ns. Total cycle time = 383ns.
    // AMD-766 datasheet notes that C1A4C register(0x5C) should be left to default value when using PIO.
    const int mode   = minPIOcycle <= 383 ? 1 : 0;
    const int result = BootIdeSetTransferMode(nIndexDrive, 0x08 | mode);

    debugSPIPrint(DEBUG_IDE_DRIVER, "Minimum PIO cycle for HDD is %u. Setting PIO mode %u.\n", minPIOcycle, mode);
    PciWriteDword(BUS_0, DEV_9, FUNC_0, 0x58, mode == 1 ? 0x65656565 : 0xA8A8A8A8);

    if (result) {
        debugSPIPrint(DEBUG_IDE_DRIVER, "BootIdeSetPIOMode:Drive %d: Cannot set PIO mode.\n", nIndexDrive);
        printk("\nBootIdeSetPIOMode:Drive %d: Cannot set PIO mode.\n", nIndexDrive);
    }
}

static int BootIdeSetMultimodeSectors(const int nIndexDrive, uint8_t nbSectors) {
    const uint32_t     uIoBase = tsaHarddiskInfo[nIndexDrive].m_fwPortBase;
    tsIdeCommandParams tsicp   = selectDrive(nIndexDrive);
    uint16_t           drive_info[IDE_IDENTIFY_WORDS];

    BootIdeWaitNotBusy(uIoBase);

    tsicp.m_bCountSector = nbSectors; // Only relevant register(excluding Command register)
    if (BootIdeIssueAtaCommand(uIoBase, IDE_CMD_SET_MULTIPLE_MODE, &tsicp)) {
        return 1;
    }

    BootIdeWaitNotBusy(uIoBase);

    if (identifyDrive(uIoBase, &tsicp, drive_info)) { // Check back our change
        return 1;
    }

    // bit8 should be 1 if MULTIPLE READ/WRITE commands are enabled.
    const bool worked                               = (nbSectors + 0x0100) == (drive_info[59] & 0x01FF);
    tsaHarddiskInfo[nIndexDrive].m_maxBlockTransfer = worked ? nbSectors : 0;
    return 0; // No error.
}

static int initHardDrive(const int nIndexDrive, const uint16_t* drive_info) {
    tsHarddiskInfo* info = &tsaHarddiskInfo[nIndexDrive];

    readSecurityState(info, drive_info);
    if (isXBE() == false && (info->m_securitySettings & 0x0004)) { // Drive in locked status
        unlockDrive(nIndexDrive);
    }

    // Useful for READ/WRITE_MLTIPLE commands
    info->m_maxBlockTransfer = drive_info[47] & 0x00FF;
    debugSPIPrint(DEBUG_IDE_DRIVER, "HDD support multiple sector transfers of %u sectors per command\n", info->m_maxBlockTransfer);

    // ATA specs require that we send SET MULTIPLE MOD command at least once to enable MULTIPLE READ/WRITE
    // commands. We send the SET MULTIPLE MODE command with the default number of sector per block.
    // But first let's check if we need to.
    // If bit8 of word 59 is set along with a valid sector/block value, we don't need to send command.
    if ((info->m_maxBlockTransfer + 0x0100) != (drive_info[59] & 0x01FF)) {
        debugSPIPrint(DEBUG_IDE_DRIVER, "Setting HDD Mutimode sectors to maximum sector per transfer.\n");
        if (BootIdeSetMultimodeSectors(nIndexDrive, info->m_maxBlockTransfer)) {
            printk("\n\n\n\n\n\n\n\nUnable to change Multimode's sectors per block.");
            debugSPIPrint(DEBUG_IDE_DRIVER, "Unable to change Multimode's sectors per block.\n");
            wait_ms(3000);
            return 1;
        }
    }

    setPIOMode(nIndexDrive, drive_info[67]);

    // See what type of partitioning it has.
    if (!(info->m_securitySettings & 0x0004)) {
        debugSPIPrint(DEBUG_IDE_DRIVER, "HDD is not locked. Attempting to read FATX magic string\n");
        if (FATXCheckFATXMagic(nIndexDrive)) {
            // report on the PartitionTable-ness of the drive contents
            debugSPIPrint(DEBUG_IDE_DRIVER, "Drive is FATX.\n");
            info->m_fHasPartitionTable = FATXCheckMBR(nIndexDrive);
        }
    }

    readSMARTState(info, drive_info);
    debugSPIPrint(DEBUG_IDE_DRIVER, "S.M.A.R.T.: supported=%u, enabled=%u, features=%u\n", info->m_fHasSMARTcapabilities, info->m_fSMARTEnabled, info->m_SMARTFeaturesSupported);
    return 0;
}

/////////////////////////////////////////////////
// BootIdeDriveInit
//
// Called by BootIdeInit for each drive
// detects and inits each drive, and the structs containing info about them

static int BootIdeDriveInit(uint32_t uIoBase, const int nIndexDrive) {
    tsHarddiskInfo* info = &tsaHarddiskInfo[nIndexDrive];
    uint16_t        drive_info[IDE_IDENTIFY_WORDS];

    memset(info, 0, sizeof(*info));
    info->m_fwPortBase          = uIoBase;
    info->m_dwCountSectorsTotal = 1;

    IoOutputByte(IDE_REG_CONTROL(uIoBase), 0x02); // kill interrupt, only bit1 needs to be set
    IoOutputByte(IDE_REG_FEATURE(uIoBase), 0x00); // kill DMA

    if (detectDrive(nIndexDrive) || readIdentifyData(uIoBase, drive_info)) {
        return 1;
    }

    VIDEO_ATTR = COLOR_GRAY;
    readDriveInfo(info, drive_info);
    info->m_fDriveExists = 1;
    printDriveInfo(nIndexDrive);

    if (info->m_fAtapi == false) {
        return initHardDrive(nIndexDrive, drive_info);
    }
    if (isXBE() == false) {
        debugSPIPrint(DEBUG_IDE_DRIVER, "Reset ATAPI device specific requirement from cold boot.\n");
        clearAtapiReset(nIndexDrive);
    }
    return 0;
}

/* -------------------------------------------------------------------------------- */

// Send the data of a security command: which password it is, and the password itself
static int sendSecurityData(uint32_t uIoBase, const uint8_t* ide_cmd_data) {
    BootIdeWaitDataReady(uIoBase);
    BootIdeWriteData(uIoBase, ide_cmd_data, IDE_SECTOR_SIZE);
    return BootIdeWaitNotBusy(uIoBase);
}

static int updateSecurityState(const int driveId, const tsIdeCommandParams* params) {
    uint16_t drive_info[IDE_IDENTIFY_WORDS];

    if (identifyDrive(tsaHarddiskInfo[driveId].m_fwPortBase, params, drive_info)) {
        return 1;
    }
    readSecurityState(&tsaHarddiskInfo[driveId], drive_info);
    // Success, hopefully.
    return 0;
}

int DriveSecurityChange(uint32_t uIoBase, const int driveId, ide_command_t ide_cmd, uint8_t* password) {
    // Todo: Check drive is in correct state for command desired.
    const tsIdeCommandParams tsicp = getCommandParams(driveId);
    uint8_t                  ide_cmd_data[IDE_SECTOR_SIZE];

    if (BootIdeWaitNotBusy(uIoBase)) {
        return 1;
    }

    if (ide_cmd == IDE_CMD_SECURITY_SET_PASSWORD) {
        // Cromwell locks drives in high security mode (NOT maximum security mode).
        // This means that even if you lose the normal (user) password, you can
        // unlock them again using the master password set below.
        // Master password is TEAMASSEMBLY (in ascii, NULL padded)

        // We first lock the drive with the master password
        // Just in case we ever need to unlock it in an emergency
        memset(ide_cmd_data, 0x00, sizeof(ide_cmd_data));
        ide_cmd_data[0] = 0x01; // Master password flag
        memcpy(&ide_cmd_data[2], "TEAMASSEMBLY", 12);

        // Keep same Master Password Identifier.
        if (tsaHarddiskInfo[driveId].m_masterPassSupport != 0xFFFF) {
            memcpy(&ide_cmd_data[34], &tsaHarddiskInfo[driveId].m_masterPassSupport, 2);
        }

        if (BootIdeIssueAtaCommand(uIoBase, ide_cmd, &tsicp)) {
            return 1;
        }
        if (sendSecurityData(uIoBase, ide_cmd_data)) {
            printk("\nSetting Master Password failed.");
            return 1;
        }
    }

    // Password is only 20 bytes long - the rest is 0-padded.
    memset(ide_cmd_data, 0x00, sizeof(ide_cmd_data));
    memcpy(&ide_cmd_data[2], password, 20);

    if (BootIdeIssueAtaCommand(uIoBase, ide_cmd, &tsicp) || sendSecurityData(uIoBase, ide_cmd_data)) {
        return 1;
    }
    return updateSecurityState(driveId, &tsicp);
}

int HDD_SECURITY_SendATACommand(int nIndexDrive, ide_command_t ATACommand, char* password, bool masterPassword) {
    const uint32_t           uIoBase        = tsaHarddiskInfo[nIndexDrive].m_fwPortBase;
    const tsIdeCommandParams tsicp          = getCommandParams(nIndexDrive);
    uint32_t                 passwordLength = 20;
    uint8_t                  ide_cmd_data[IDE_SECTOR_SIZE];

    BootIdeWaitNotBusy(uIoBase);

    memset(ide_cmd_data, 0x00, sizeof(ide_cmd_data));

    if (masterPassword && (ATACommand == IDE_CMD_SECURITY_UNLOCK || ATACommand == IDE_CMD_SECURITY_DISABLE)) {
        debugSPIPrint(DEBUG_IDE_DRIVER, "Setting bit for Master Password usage.\n");
        ide_cmd_data[0] = 0x01; // Master password flag
    }

    // Master passwords are text. The user password is a 20 byte hash that can contain zeros.
    if (masterPassword) {
        passwordLength = strlen(password);
        if (passwordLength > 32) {
            passwordLength = 32;
        }
    }
    memcpy(&ide_cmd_data[2], password, passwordLength);

    if (masterPassword && tsaHarddiskInfo[nIndexDrive].m_masterPassSupport != 0xFFFF && ATACommand == IDE_CMD_SECURITY_SET_PASSWORD) {
        ide_cmd_data[34] = 1;
        debugSPIPrint(DEBUG_IDE_DRIVER, "HDD support MasterPassword Index. Setting this to \"1\".\n");
    }

    if (BootIdeIssueAtaCommand(uIoBase, ATACommand, &tsicp) || sendSecurityData(uIoBase, ide_cmd_data)) {
        return 1;
    }

    // check that we are unlocked
    debugSPIPrint(DEBUG_IDE_DRIVER, "Security change command sent. Refreshing drives properties.\n");
    return updateSecurityState(nIndexDrive, &tsicp);
}

// Calculate the hdd password from the EEPROM and the serial / model number. key gets 20 bytes.
int CalculateDrivePassword(const int driveId, uint8_t* key, uint8_t* eepromPtr) {
    uint8_t baKeyFromEEPROM[0x10], baEeprom[0x30];

    if (eepromPtr == NULL || key == NULL) {
        return 1;
    }

    memcpy(baEeprom, eepromPtr, sizeof(baEeprom)); // first 0x30 bytes from EEPROM image we picked up earlier
    if (BootHddKeyGenerateEepromKeyData(baEeprom, baKeyFromEEPROM) == EEPROM_EncryptInvalid) {
        return 1; // Failed to generate a key
    }

    HMAC_SHA1(key, baKeyFromEEPROM, sizeof(baKeyFromEEPROM),
              tsaHarddiskInfo[driveId].m_szIdentityModelNumber,
              tsaHarddiskInfo[driveId].m_length,
              tsaHarddiskInfo[driveId].m_szSerial,
              tsaHarddiskInfo[driveId].s_length);
    return 0;
}


/////////////////////////////////////////////////
// BootIdeInit
//
// Called at boot-time to init and detect connected devices

int BootIdeInit(void) {
    IoOutputByte(IDE_BUS_MASTER + 0, 0x00); // stop bus mastering
    IoOutputByte(IDE_BUS_MASTER + 2, 0x62); // DMA possible for both drives

    // Init both master and slave
    debugSPIPrint(DEBUG_IDE_DRIVER, "IDE init for Master drive\n");
    BootIdeDriveInit(IDE_BASE1, 0);
    debugSPIPrint(DEBUG_IDE_DRIVER, "IDE init for Slave drive\n");
    BootIdeDriveInit(IDE_BASE1, 1);

    if (tsaHarddiskInfo[0].m_fDriveExists) {
        // Go back to the master. If there's no slave, leaving it selected makes the next command fail.
        selectDrive(0);
    }

    const uint8_t conductors              = getSharedCableConductors(tsaHarddiskInfo[0].m_bCableConductors, tsaHarddiskInfo[1].m_bCableConductors);
    tsaHarddiskInfo[0].m_bCableConductors = conductors;
    tsaHarddiskInfo[1].m_bCableConductors = conductors;
    debugSPIPrint(DEBUG_IDE_DRIVER, "IDE cable conductors: %u (0 = unknown)\n", conductors);

    // Fastest mode of the master drive. More than UDMA2 needs 80 conductors.
    int udmaMode = 2;
    if (conductors == 80) {
        for (udmaMode = 5; udmaMode > 0 && !(tsaHarddiskInfo[0].m_wAtaRevisionSupported & (1 << udmaMode)); udmaMode--)
            ;
    }
    debugSPIPrint(DEBUG_IDE_DRIVER, "IDE init done for both Master and Slave. UDMA%d is possible.\n", udmaMode);
    return 0;
}

// Common to all the reads and writes of a hard drive. Fills the registers that say which sector it is.
static void prepareTransfer(const int nDriveIndex, tsIdeCommandParams* params, const uint64_t block, bool use48bits) {
    const tsHarddiskInfo* info = &tsaHarddiskInfo[nDriveIndex];

    IoOutputByte(IDE_REG_CONTROL(info->m_fwPortBase), info->m_wCountHeads > 8 ? 0x0a : 0x02);

    if (use48bits) {
        params->m_wCylinderExt = (block >> 32) & 0xffff; /* 47:32 */
        params->m_bSectorExt   = (block >> 24) & 0xff;   /* 31:24 */
        params->m_wCylinder    = (block >> 8) & 0xffff;  /* 23:8 */
        params->m_bSector      = block & 0xff;           /* 7:0 */
        params->m_bDrivehead   = IDE_DH_DRIVE(nDriveIndex) | IDE_DH_LBA;
    } else if (info->m_bLbaMode == IDE_DH_CHS) { // unlikely
        const uint32_t track = block / info->m_wCountSectorsPerTrack;

        params->m_bSector    = 1 + (block % info->m_wCountSectorsPerTrack);
        params->m_wCylinder  = track / info->m_wCountHeads;
        params->m_bDrivehead = IDE_DH_DEFAULT | IDE_DH_HEAD(track % info->m_wCountHeads) | IDE_DH_DRIVE(nDriveIndex) | IDE_DH_CHS;
    } else {
        params->m_bSector    = block & 0xff;            /* lower byte of block (lba) */
        params->m_wCylinder  = (block >> 8) & 0xffff;   /* middle 2 bytes of block (lba) */
        params->m_bDrivehead = IDE_DH_DEFAULT |         /* set bits that must be on */
                               ((block >> 24) & 0x0f) | /* lower nibble of byte 3 of block */
                               IDE_DH_DRIVE(nDriveIndex) |
                               IDE_DH_LBA;
    }
}

/////////////////////////////////////////////////
// BootIdeReadSector
//
// Read an absolute sector from the device
// knows if it should use ATA or ATAPI according to HDD or DVD
// This is the main function for reading things from a drive

#define IDE_READ_DATA_FAILED 2 // The command was accepted but the data didn't come

static int readAtapiSector(const int nDriveIndex, void* pbBuffer, const uint64_t block, int n_bytes) {
    const uint32_t uIoBase                   = tsaHarddiskInfo[nDriveIndex].m_fwPortBase;
    uint8_t        packet[ATAPI_PACKET_SIZE] = {0x28, 0, block >> 24, block >> 16, block >> 8, block, 0, 0, 1}; // READ, 1 sector
    uint8_t        senseData[256];
    int            nReturn;

    IoInputByte(IDE_REG_STATUS(uIoBase));
    if (IoInputByte(IDE_REG_STATUS(uIoBase)) & 1) {                                     // sticky error
        if (IoInputByte(IDE_REG_ERROR(uIoBase)) & 0x20) {                               // needs attention
            BootIdeAtapiAdditionalSenseCode(nDriveIndex, senseData, sizeof(senseData)); // clears NEED ATTENTION
        }
    }

    BootIdeWaitNotBusy(uIoBase);

    if (n_bytes < ATAPI_SECTOR_SIZE || BootIdeIssueAtapiPacketCommandAndPacket(nDriveIndex, packet)) {
        return 1;
    }

    nReturn = getAtapiLength(uIoBase);
    if (nReturn > ATAPI_SECTOR_SIZE) {
        nReturn = ATAPI_SECTOR_SIZE;
    }
    if (BootIdeReadData(uIoBase, pbBuffer, nReturn) || nReturn < ATAPI_SECTOR_SIZE) { // Error or incomplete sector
        return IDE_READ_DATA_FAILED;
    }
    return 0;
}

static int BootIdeReadSectorOnce(const int nDriveIndex, void* pbBuffer, const uint64_t block, int byte_offset, int n_bytes) {
    const bool     use48bits = block >= IDE_LBA48_START;
    const uint32_t uIoBase   = tsaHarddiskInfo[nDriveIndex].m_fwPortBase;
    uint8_t        baBufferSector[IDE_SECTOR_SIZE];

    if (!tsaHarddiskInfo[nDriveIndex].m_fDriveExists) {
        return 4;
    }

    tsIdeCommandParams tsicp = selectDrive(nDriveIndex);
    if (tsaHarddiskInfo[nDriveIndex].m_fAtapi) {
        return readAtapiSector(nDriveIndex, pbBuffer, block, n_bytes);
    }

    prepareTransfer(nDriveIndex, &tsicp, block, use48bits);
    if (BootIdeIssueAtaCommand(uIoBase, use48bits ? IDE_CMD_READ_EXT : IDE_CMD_READ_MULTI_RETRY, &tsicp)) {
        return 1;
    }

    if (n_bytes == IDE_SECTOR_SIZE) {
        return BootIdeReadData(uIoBase, pbBuffer, IDE_SECTOR_SIZE) ? IDE_READ_DATA_FAILED : 0;
    }
    if (BootIdeReadData(uIoBase, baBufferSector, IDE_SECTOR_SIZE)) {
        return IDE_READ_DATA_FAILED;
    }
    memcpy(pbBuffer, baBufferSector + byte_offset, n_bytes);
    return 0;
}

int BootIdeReadSector(const int nDriveIndex, void* pbBuffer, const uint64_t block, int byte_offset, int n_bytes) {
    int status = 1;

    if (nDriveIndex < 0 || nDriveIndex >= 2) {
        return 1;
    }

    // The drive won't send the data of a failed command later on, the whole command has to be sent again.
    // Give up at some point, the sector may just be unreadable.
    for (int attempt = 0; attempt < 5; attempt++) {
        if (attempt > 0) {
            wait_ms(50);
        }
        status = BootIdeReadSectorOnce(nDriveIndex, pbBuffer, block, byte_offset, n_bytes);
        if (status != IDE_READ_DATA_FAILED) {
            break;
        }
    }
    return status;
}

/* -------------------------------------------------------------------------------- */


/////////////////////////////////////////////////
// BootIdeWriteSector
//
// !!!!! EXPERIMENTAL

int BootIdeWriteSector(const int nDriveIndex, const void* pbBuffer, const uint64_t block, uint8_t retry) {
    const bool use48bits = block >= IDE_LBA48_START;
    int        status;

    if (nDriveIndex < 0 || nDriveIndex >= 2) {
        return 1;
    }
    if (!tsaHarddiskInfo[nDriveIndex].m_fDriveExists) {
        return 4;
    }

    const uint32_t     uIoBase = tsaHarddiskInfo[nDriveIndex].m_fwPortBase;
    tsIdeCommandParams tsicp   = selectDrive(nDriveIndex);

    prepareTransfer(nDriveIndex, &tsicp, block, use48bits);
    if (BootIdeIssueAtaCommand(uIoBase, use48bits ? IDE_CMD_WRITE_EXT : IDE_CMD_WRITE_MULTI_RETRY, &tsicp)) {
        printk("ide error %02X...\n", IoInputByte(IDE_REG_ERROR(uIoBase)));
        return 1;
    }
    status = BootIdeWriteData(uIoBase, pbBuffer, IDE_SECTOR_SIZE);

    if (retry > 0) {
        retry -= 1;
    }

    if (status && retry) { // Status set to 1 or 2 means error. retry count must not be 0.
        printk("\nBootIdeWriteSector: write sector failed. %u retry left.", retry);
        status = BootIdeWriteSector(nDriveIndex, pbBuffer, block, retry); // Retry one more time.
    }
    return status;
}

/* -------------------------------------------------------------------------------- */


/////////////////////////////////////////////////
// BootIdeWriteMultiple
//
// Write a block of sector in a single command instead of sector by sector.
// This command will make the drive generate an IRQ only a the end of the block
// Hard drives usually allow 16 sectors per blocks.
//
// !!!!! EXPERIMENTAL
// "pbBuffer" must be of size specified by "len"
// "len" is the size in sectors. For now support up to 256 sectors per issued command. 0 = 256.
// "StartLBA is the absolute LBA value of the start of the block
// "retry" is the number of time to try to write in the event the command would fail the first time.
//             Value of 3 will write once and retry 2 times if previously failed.

int BootIdeWriteMultiple(const int nDriveIndex, const void* pbBuffer, const uint64_t startLBA, uint16_t len, uint8_t retry) {
    const uint8_t* data         = pbBuffer;
    uint32_t       remainingLen = (len == 0 || len > 256) ? 256 : len;
    const bool     use48bits    = startLBA + remainingLen >= IDE_LBA48_START;
    int            status       = 0;

    if (nDriveIndex < 0 || nDriveIndex >= 2) {
        printk("\nunknown drive\n");
        return 1;
    }
    if (!tsaHarddiskInfo[nDriveIndex].m_fDriveExists) {
        return 4;
    }

    const uint32_t uIoBase   = tsaHarddiskInfo[nDriveIndex].m_fwPortBase;
    const uint32_t blockSize = tsaHarddiskInfo[nDriveIndex].m_maxBlockTransfer;
    if (blockSize == 0) {
        // Drive doesn't support WRITE MULTIPLE
        for (uint32_t i = 0; i < remainingLen && status == 0; i++) {
            status = BootIdeWriteSector(nDriveIndex, &data[i * IDE_SECTOR_SIZE], startLBA + i, retry);
        }
        return status;
    }

    tsIdeCommandParams tsicp = selectDrive(nDriveIndex);
    prepareTransfer(nDriveIndex, &tsicp, startLBA, use48bits);
    tsicp.m_bCountSector = remainingLen & 0xff; // 0 = 256 sectors.
    if (use48bits) {
        tsicp.m_bCountSectorExt = remainingLen >> 8; // The count is 16 bits wide here, 0 = 65536 sectors.
    }

    if (BootIdeIssueAtaCommand(uIoBase, use48bits ? IDE_CMD_WRITE_MULTIPLE_EXT : IDE_CMD_WRITE_MULTIPLE, &tsicp)) {
        printk("\nide error %02X...\n", IoInputByte(IDE_REG_ERROR(uIoBase)));
        return 1;
    }

    // The last block can be a partial one. An error ends the command, the drive doesn't want the other blocks then.
    while (remainingLen > 0 && status == 0) {
        const uint32_t count = remainingLen < blockSize ? remainingLen : blockSize;

        status               = BootIdeWriteData(uIoBase, data, count * IDE_SECTOR_SIZE);
        data += count * IDE_SECTOR_SIZE;
        remainingLen -= count;
    }

    if (retry > 0) {
        retry -= 1;
    }
    if (status && retry) { // Status set to 1 or 2 means error. retry count must not be 0.
        printk("\nBootIdeWriteMultiple: write sector failed. %u retry left.", retry);

        // Retry (partial) block from the sector where it failed.
        status = BootIdeWriteMultiple(nDriveIndex, pbBuffer, startLBA, len, retry); // Retry one more time.
    }
    return status;
}

static ide_command_t getFlushCommand(const int nDriveIndex) {
    return tsaHarddiskInfo[nDriveIndex].m_dwCountSectorsTotal >= IDE_LBA48_START ? IDE_CMD_CACHE_FLUSH_EXT : IDE_CMD_CACHE_FLUSH;
}

// Wait until everything written so far is on the disk, not just in the drive's cache. Returns 0 if it is.
int BootIdeFlushCache(const int nDriveIndex) {
    if (nDriveIndex < 0 || nDriveIndex >= 2 || !tsaHarddiskInfo[nDriveIndex].m_fDriveExists) {
        return 4;
    }

    const uint32_t           uIoBase = tsaHarddiskInfo[nDriveIndex].m_fwPortBase;
    const ide_command_t      command = getFlushCommand(nDriveIndex);
    const tsIdeCommandParams tsicp   = selectDrive(nDriveIndex);

    if (BootIdeIssueAtaCommand(uIoBase, command, &tsicp)) {
        // Command aborted: the drive is too old to know it. There's nothing more to do then.
        return (IoInputByte(IDE_REG_ERROR(uIoBase)) & 0x04) ? 0 : 1;
    }
    return 0;
}

// Like BootIdeWaitNotBusy(), with less patience as the power goes off anyway. Returns false if it stays busy.
static bool waitUntilIdle(uint32_t uIoBase) {
    const uint32_t start = IoInputDword(0x8008); // Counts at 3.58 MHz

    wait_us_blocking(1); // The busy bit takes 400ns to be valid after a command or after selecting a drive
    while (IoInputByte(IDE_REG_STATUS(uIoBase)) & 0x80) {
        if (IoInputDword(0x8008) - start > IDE_STANDBY_TIMEOUT_TICKS) {
            return false;
        }
    }
    return true;
}

// Parks the heads, the disks keep spinning. Usually takes less than half a second. Returns false if they aren't parked.
static bool unloadHeads(uint32_t uIoBase) {
    // The feature and the address make it park. The command alone would only leave the heads where they are.
    IoOutputByte(IDE_REG_FEATURE(uIoBase), 0x44);
    IoOutputByte(IDE_REG_SECTOR_COUNT(uIoBase), 0);
    IoOutputByte(IDE_REG_SECTOR_NUMBER(uIoBase), 0x4C);
    IoOutputByte(IDE_REG_CYLINDER_LSB(uIoBase), 0x4E);
    IoOutputByte(IDE_REG_CYLINDER_MSB(uIoBase), 0x55);
    IoOutputByte(IDE_REG_COMMAND(uIoBase), IDE_CMD_IDLE_IMMEDIATE);

    return waitUntilIdle(uIoBase) && (IoInputByte(IDE_REG_STATUS(uIoBase)) & 0x01) == 0 &&
           IoInputByte(IDE_REG_SECTOR_NUMBER(uIoBase)) == 0xC4; // What it answers once they are
}

// Errors don't matter: old or locked drives can refuse to flush, and the power goes off anyway.
static void prepareForPowerCut(const bool isStopping) {
    for (int i = 0; i < 2; i++) {
        const uint32_t uIoBase = tsaHarddiskInfo[i].m_fwPortBase;

        if (!tsaHarddiskInfo[i].m_fDriveExists || tsaHarddiskInfo[i].m_fAtapi) {
            continue;
        }
        if (!waitUntilIdle(uIoBase)) {
            return; // Both drives share the cable, the other one can't be used either
        }
        selectDrive(i);
        if (!waitUntilIdle(uIoBase)) {
            return;
        }
        IoOutputByte(IDE_REG_COMMAND(uIoBase), getFlushCommand(i));
        if (!waitUntilIdle(uIoBase)) {
            return;
        }
        if (!isStopping && tsaHarddiskInfo[i].m_fCanUnload && unloadHeads(uIoBase)) {
            continue;
        }
        if (!waitUntilIdle(uIoBase)) {
            return;
        }
        IoOutputByte(IDE_REG_COMMAND(uIoBase), IDE_CMD_STANDBY_IMMEDIATE);
        if (!waitUntilIdle(uIoBase)) {
            return;
        }
    }
}

// Write the caches of the hard drives and park their heads. For right before the power is cut for a moment: stopping
// the disks takes seconds, and starting them again even more. Drives that can't only park are stopped.
void BootIdePark(void) {
    prepareForPowerCut(false);
}

// Write the caches of the hard drives, park their heads and stop them. Only for right before the power is turned off.
void BootIdeStandby(void) {
    prepareForPowerCut(true);
}

// params must come from selectDrive(). smart_cmd is the SMART subcommand.
static int issueSMARTCommand(uint32_t uIoBase, uint8_t smart_cmd, tsIdeCommandParams* params) {
    BootIdeWaitNotBusy(uIoBase);
    params->m_wCylinder = SMART_SIGNATURE;
    IoOutputByte(IDE_REG_FEATURE(uIoBase), smart_cmd);
    return BootIdeIssueAtaCommand(uIoBase, IDE_CMD_SMART, params);
}

// Send SMART commands. Specify input command by smart_cmd.
// Return true if error.
bool driveToggleSMARTFeature(int nDriveIndex, uint16_t smart_cmd) {
    const uint32_t     uIoBase = tsaHarddiskInfo[nDriveIndex].m_fwPortBase;
    tsIdeCommandParams tsicp   = selectDrive(nDriveIndex);
    uint16_t           drive_info[IDE_IDENTIFY_WORDS];

    if (issueSMARTCommand(uIoBase, smart_cmd, &tsicp)) {
        return true;
    }

    BootIdeWaitNotBusy(uIoBase);

    if (identifyDrive(uIoBase, &tsicp, drive_info)) { // Check back our change
        return true;
    }
    readSMARTState(&tsaHarddiskInfo[nDriveIndex], drive_info);
    return false;
}

// 0 if the drive is fine, 1 if it's about to fail, -1 if it can't tell.
int driveSMARTRETURNSTATUS(int nDriveIndex) {
    const uint32_t     uIoBase = tsaHarddiskInfo[nDriveIndex].m_fwPortBase;
    tsIdeCommandParams tsicp   = selectDrive(nDriveIndex);
    uint16_t           w;

    tsicp.m_bSector = 1; // Summary SMART error log
    if (issueSMARTCommand(uIoBase, SMART_RETURN_STATUS, &tsicp)) {
        return -1;
    }

    BootIdeWaitNotBusy(uIoBase);
    wait_us_blocking(1);

    w = IoInputByte(IDE_REG_CYLINDER_LSB(uIoBase));
    w |= IoInputByte(IDE_REG_CYLINDER_MSB(uIoBase)) << 8;

    if (IoInputByte(IDE_REG_STATUS(uIoBase)) & 1) { // error
        return -1;
    }

    if (w == SMART_SIGNATURE) {
        return 0;
    }
    if (w == SMART_FAILURE_PREDICTED) { // Threshold exceeded condition.
        return 1;
    }
    printk("\nWeird SMART status : %04X", w);
    return -1;
}

// Read the attribute values (0xD0) or the attribute thresholds (0xD1). buffer must be able to hold 512 bytes.
bool driveSMARTReadData(const int nDriveIndex, const uint8_t smart_cmd, uint8_t* buffer) {
    const uint32_t     uIoBase  = tsaHarddiskInfo[nDriveIndex].m_fwPortBase;
    tsIdeCommandParams tsicp    = selectDrive(nDriveIndex);
    uint8_t            checksum = 0;

    tsicp.m_bSector             = 1; // Some drives want this for the thresholds
    if (issueSMARTCommand(uIoBase, smart_cmd, &tsicp) || BootIdeReadData(uIoBase, buffer, IDE_SECTOR_SIZE)) {
        return false;
    }

    // All the bytes add up to 0
    for (int i = 0; i < IDE_SECTOR_SIZE; i++) {
        checksum += buffer[i];
    }
    return checksum == 0;
}
