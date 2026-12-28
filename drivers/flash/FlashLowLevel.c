/*
 * FlashLowLevel.c
 *
 *  Created on: Oct 18, 2016
 *      Author: cromwelldev
 */

#include "FlashLowLevel.h"
#include "FlashHelpers.h"
#include "cromwell.h"
#include "flashtypes.h"
#include "lib/LPCMod/xblastDebug.h"
#include "lib/time/timeManagement.h"
#include "memory_layout.h"
#include "string.h"

// Variables
static bool          is28xxxProtocol;
static bool          isByteMode; // 16-bit chip on a 8-bit bus. Its registers are twice as far.
static bool          firstBusyRead;
static unsigned char lastStatusRegisterState;

// Internal functions
static bool          _28xxxDeviceIsBusy(void);
static bool          _29xxxDeviceIsBusy(void);
static void          _ResetFlashICStateMachine(void);
static void          _28xxxResetFlashICStateMachine(void);
static void          _29xxxResetFlashICStateMachine(void);

static void          _ReadDeviceIDBytes(KNOWN_FLASH_TYPE *output);
static void          _28xxxReadDeviceID(KNOWN_FLASH_TYPE *output);
static void          _29xxxReadDeviceID(KNOWN_FLASH_TYPE *output);

static void          _28xxxReadLocks(void);
static bool          _MatchDevice(const KNOWN_FLASH_TYPE *output);

static void          _28xxxWriteBytes(unsigned char byte, unsigned int addr);
static void          _29xxxWriteBytes(unsigned char byte, unsigned int addr);

static void          _28xxxSectorErase(unsigned int addr);
static void          _29xxxSectorErase(unsigned int addr);
static void          _28xxxBlockErase(unsigned int addr);
static void          _29xxxBlockErase(unsigned int addr);
static void          _29xxxChipErase(void);
static void          _29xxxCommonEraseSequence(void);
static void          _29xxxUnlock(void);
static void          _29xxxSendCommand(unsigned char command);

static void          FlashLowLevel_RawWrite(int addr, int val);
static void          FlashLowLevel_RawWrite(int addr, int val) {
    debugSPIPrint(DEBUG_FLASH_LOWLEVEL, "W %04X=%02X\n", addr, val);
    FlashLowLevel_BusWrite(addr, val);
}

void FlashLowLevel_Init(void) {
    is28xxxProtocol = false;
    isByteMode      = false;
    memset(&flashDevice, 0x00, sizeof(flashDevice));
    flashDevice.m_pbMemoryMappedStartAddress = (unsigned char *)LPCFlashadress;
    debugSPIPrint(DEBUG_FLASH_LOWLEVEL, "Setting LPC address to 0x%08X\n", LPCFlashadress);
}

void FlashLowLevel_SetByteMode(bool enable) {
    isByteMode = enable;
}

bool FlashLowLevel_ReadDevice(void) {
    KNOWN_FLASH_TYPE flashRead;
    bool             retry = true;

    firstBusyRead          = true;

    while (1) {
        _ResetFlashICStateMachine();
        _ReadDeviceIDBytes(&flashRead);

        debugSPIPrint(DEBUG_FLASH_LOWLEVEL, "Read device ID. manf=0x%02X  dev=0x%02X\n", flashRead.m_bManufacturerId, flashRead.m_bDeviceId);

        if (_MatchDevice(&flashRead)) {
            // Found Device.
            debugSPIPrint(DEBUG_FLASH_LOWLEVEL, "m_support4KBErase = %d\n", flashDevice.flashType.m_support4KBErase);
            if (flashDevice.flashType.m_support4KBErase & 2) {
                debugSPIPrint(DEBUG_FLASH_LOWLEVEL, "confirm m_support4KBErase = %d\n", flashDevice.flashType.m_support4KBErase);
                is28xxxProtocol = true; // 28xxx may not be detected depending on the device (for example Sharp LH28F008SCT)
                _28xxxReadLocks();
                _28xxxResetFlashICStateMachine(); // 29xxx init could leave it in a weird state
            }
            debugSPIPrint(DEBUG_FLASH_LOWLEVEL, "Found matching device: %s\n", flashDevice.flashType.m_szFlashDescription);
            debugSPIPrint(DEBUG_FLASH_LOWLEVEL, "Additional info: %s\n", flashDevice.m_szAdditionalErrorInfo);
            debugSPIPrint(DEBUG_FLASH_LOWLEVEL, "Can Erase/Write: %s\n", flashDevice.m_fIsBelievedCapableOfWriteAndErase ? "Yes" : "No");
            return true;
        }

        if (retry == true) {
            // Device not found, try other method.
            is28xxxProtocol = !is28xxxProtocol;
            debugSPIPrint(DEBUG_FLASH_LOWLEVEL, "is28xxxProtocol: %s\n", is28xxxProtocol ? "true" : "false");
            retry = false;
        } else {
            // Tried both method. No device found.
            debugSPIPrint(DEBUG_FLASH_LOWLEVEL, "Device not found...\n");
            // It can still be read. Leave ID mode, and don't keep the 28xxx protocol: on a write protected chip,
            // the status it reads is BIOS data and the device could look busy forever.
            is28xxxProtocol = false;
            _29xxxResetFlashICStateMachine();
            _28xxxResetFlashICStateMachine();
            return false;
        }
    }
}

bool FlashLowLevel_DeviceIsBusy(void) {
    if (is28xxxProtocol) {
        return _28xxxDeviceIsBusy();
    }

    return _29xxxDeviceIsBusy();
}

static bool _28xxxDeviceIsBusy(void) {
    FlashLowLevel_RawWrite(0x5555, 0x70);
    lastStatusRegisterState = FlashLowLevel_ReadByte(0);

    if ((lastStatusRegisterState & 0x80) == 0) {
        // Device is busy
        return true;
    }

    FlashLowLevel_RawWrite(0x5555, 0x50); // Clear status register
    FlashLowLevel_RawWrite(0x5555, 0xff); // Reset

    if (lastStatusRegisterState & 0x7e) {
        flashDevice.m_fIsBelievedCapableOfWriteAndErase = false;
        if (lastStatusRegisterState & 0x08) {
            strcpy(flashDevice.m_szAdditionalErrorInfo, "This chip requires +5V on pin 11 (Vpp).");
        } else if ((lastStatusRegisterState & 0x02) == 0 || flashDevice.m_szAdditionalErrorInfo[0] == '\0') { // For a locked block, keep the lock details
            sprintf(flashDevice.m_szAdditionalErrorInfo, "Chip status: 0x%02X", lastStatusRegisterState);
        }
    }

    return false;
}

static bool _29xxxDeviceIsBusy(void) {
    unsigned char oldStatusByteValue = lastStatusRegisterState;
    lastStatusRegisterState          = FlashLowLevel_ReadByte(0);

    if (firstBusyRead || ((oldStatusByteValue & 0x40) != (lastStatusRegisterState & 0x40))) {
        firstBusyRead = false;
        return true;
    }

    firstBusyRead = true;
    return false;
}

static void _ResetFlashICStateMachine(void) {
    if (is28xxxProtocol) {
        _28xxxResetFlashICStateMachine();
    } else {
        _29xxxResetFlashICStateMachine();
    }
}

static void _28xxxResetFlashICStateMachine(void) {
    FlashLowLevel_RawWrite(0x5555, 0xff);
}

static void _29xxxUnlock(void) {
    FlashLowLevel_RawWrite(isByteMode ? 0xaaaa : 0x5555, 0xaa);
    FlashLowLevel_RawWrite(isByteMode ? 0x5555 : 0x2aaa, 0x55);
}

static void _29xxxSendCommand(unsigned char command) {
    _29xxxUnlock();
    FlashLowLevel_RawWrite(isByteMode ? 0xaaaa : 0x5555, command);
}

static void _29xxxResetFlashICStateMachine(void) {
    _29xxxSendCommand(0xf0);
}

static void _ReadDeviceIDBytes(KNOWN_FLASH_TYPE *output) {
    if (is28xxxProtocol) {
        _28xxxReadDeviceID(output);
    } else {
        _29xxxReadDeviceID(output);
    }
}
static void _28xxxReadDeviceID(KNOWN_FLASH_TYPE *output) {
    FlashLowLevel_RawWrite(0x5555, 0x90);
    output->m_bManufacturerId = FlashLowLevel_ReadByte(0);
    FlashLowLevel_RawWrite(0x5555, 0x90);
    output->m_bDeviceId = FlashLowLevel_ReadByte(1);
}

static void _29xxxReadDeviceID(KNOWN_FLASH_TYPE *output) {
    _29xxxSendCommand(0x90);
    output->m_bManufacturerId = FlashLowLevel_ReadByte(0);
    output->m_bDeviceId       = FlashLowLevel_ReadByte(isByteMode ? 2 : 1);
    FlashLowLevel_RawWrite(0x5555, 0xf0);
}

static void _28xxxReadLocks(void) {
    unsigned int length;

    FlashLowLevel_RawWrite(0x5555, 0x90);
    if (FlashLowLevel_ReadByte(0x03) == 0) { // Master Lock Configuration Code
        return;
    }

    flashDevice.m_fIsBelievedCapableOfWriteAndErase = false;
    length                                          = sprintf(flashDevice.m_szAdditionalErrorInfo, "Master Lock SET  Block(64KB) Locks: ");
    for (unsigned int block = 0; block < flashDevice.flashType.m_dwLengthInBytes; block += 0x10000) {
        FlashLowLevel_RawWrite(0x5555, 0x90);
        length += sprintf(&flashDevice.m_szAdditionalErrorInfo[length], "%u", FlashLowLevel_ReadByte(block | 0x0002) & 1);
    }
    FlashLowLevel_RawWrite(0x5555, 0x50);
}

static bool _MatchDevice(const KNOWN_FLASH_TYPE *output) {
    unsigned int i = 0;

    while (aknownflashtypesDefault[i].m_bDeviceId != 0) {
        if (aknownflashtypesDefault[i].m_bManufacturerId == output->m_bManufacturerId &&
            aknownflashtypesDefault[i].m_bDeviceId == output->m_bDeviceId) {
            flashDevice.flashType                           = aknownflashtypesDefault[i];
            flashDevice.m_szAdditionalErrorInfo[0]          = '\0';
            flashDevice.m_fIsBelievedCapableOfWriteAndErase = true;

            return true;
        }

        i++;
    }

    return false;
}

void FlashLowLevel_WriteByte(unsigned char byte, unsigned int addr) {
    if (is28xxxProtocol) {
        _28xxxWriteBytes(byte, addr);
    } else {
        _29xxxWriteBytes(byte, addr);
    }
}

static void _28xxxWriteBytes(unsigned char byte, unsigned int addr) {
    FlashLowLevel_RawWrite(addr, 0x40);
    FlashLowLevel_RawWrite(addr, byte);
}

static void _29xxxWriteBytes(unsigned char byte, unsigned int addr) {
    _29xxxSendCommand(0xa0);
    FlashLowLevel_RawWrite(addr, byte);
}

void FlashLowLevel_InititiateSectorErase(unsigned int addr) // 4KB
{
    if (is28xxxProtocol) {
        _28xxxSectorErase(addr);
    } else {
        _29xxxSectorErase(addr);
    }
}

static void _28xxxSectorErase(unsigned int addr) {
    _28xxxBlockErase(addr); // Sector erase not supported
}

static void _29xxxSectorErase(unsigned int addr) {
    _29xxxCommonEraseSequence();
    FlashLowLevel_RawWrite(addr, 0x30);
}

void FlashLowLevel_InititiateBlockErase(unsigned int addr) // 64KB
{
    if (is28xxxProtocol) {
        _28xxxBlockErase(addr);
    } else {
        _29xxxBlockErase(addr);
    }
}

static void _28xxxBlockErase(unsigned int addr) {
    FlashLowLevel_RawWrite(0x5555, 0x50); // Clear status register
    FlashLowLevel_RawWrite(addr, 0x20);
    FlashLowLevel_RawWrite(addr, 0xd0);
}

static void _29xxxBlockErase(unsigned int addr) {
    _29xxxCommonEraseSequence();
    FlashLowLevel_RawWrite(addr, 0x50);
}

void FlashLowLevel_InititiateChipErase(void) {
    if (is28xxxProtocol) {
        // 28xxx does not support chip erase
        return;
    }

    _29xxxChipErase();
}

static void _29xxxChipErase(void) {
    if (isByteMode) {
        return; // Only the Xenium needs this mode. Never erase XeniumOS and its recovery.
    }

    _29xxxCommonEraseSequence();
    FlashLowLevel_RawWrite(0x5555, 0x10);
}

static void _29xxxCommonEraseSequence(void) {
    _29xxxSendCommand(0x80);
    _29xxxUnlock();
}
