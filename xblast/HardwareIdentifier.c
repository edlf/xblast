// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * HardwareIdentifier.c
 *
 *  Created on: Jan 3, 2017
 *      Author: cromwelldev
 */

#include "HardwareIdentifier.h"
#include "BootVideo.h"
#include "FlashDriver.h"
#include "FlashLowLevel.h"
#include "ModchipRegisters.h"
#include "PciSetup.h"
#include "boot.h"
#include "cpu.h"
#include "encoder.h"
#include "gpu.h"
#include "i2c.h"
#include "pci.h"
#include "xblast/modchip/ModchipControl.h"
#include "xblast/modchip/Modxo.h"
#include "xblast/modchip/Xenium.h"
#include <stddef.h>

static uint16_t                modchipId; // MODCHIP_ID_
static bool                    isPreEditionFound;
static uint16_t                cpuSpeed;
static uint32_t                cpuSignature;
static XboxMotherboardRevision mbVersion;
static uint8_t                 mcpxRevision;
static uint8_t                 gpuRevision;
static const char*             xbox_mb_rev[8] =
    {
        "DevKit",
        "DebugKit",
        "1.0",
        "1.1",
        "1.2/1.3",
        "1.4/1.5",
        "1.6/1.6b",
        "Unknown"};

static bool isFlashFound(uint8_t manufacturerId, uint8_t deviceId) {
    return Flash_ReadDeviceInfo() && flashDevice.type.manufacturerId == manufacturerId && flashDevice.type.deviceId == deviceId;
}

static bool identifyXenium(void) {
    if (Xenium_isDetected() == false) {
        return false;
    }

    Xenium_init(); // Before the flash chip is used

    // Nothing else answers there, but make sure before using its registers.
    FlashLowLevel_SetByteMode(true);
    if (isFlashFound(0x01, 0xC4) == false) {
        debugSPIPrint(DEBUG_HW_ID, "Looks like a Xenium, but its flash chip was NOT detected.\n");
        FlashLowLevel_SetByteMode(false);
        return false;
    }

    debugSPIPrint(DEBUG_HW_ID, "Xenium detected on LPC bus.\n");
    Xenium_selectBank(FlashBank_OSBank); // The bank can't always be read after using the flash chip, until one is selected
    modchipId        = MODCHIP_ID_XENIUM;
    TSOPRecoveryMode = 0;
    return true;
}

static bool identifyModxo(void) {
    if (Modxo_isDetected() == false) {
        return false;
    }
    if (Modxo_init() == false) {
        debugSPIPrint(DEBUG_HW_ID, "Found a Modxo, but we were NOT started from it.\n");
        return false;
    }

    debugSPIPrint(DEBUG_HW_ID, "Modxo detected on LPC bus. Flash: %uMB\n", Modxo_getFlashSize() / (1024 * 1024));
    modchipId        = MODCHIP_ID_MODXO;
    TSOPRecoveryMode = 0;
    return true;
}

static bool isSmartXX(uint16_t id) {
    return id == MODCHIP_ID_XX1 ||
           id == MODCHIP_ID_XX2 ||
           id == MODCHIP_ID_XXOPX ||
           id == MODCHIP_ID_XX3;
}

#define X3_EEPROM_ADDRESS 0x51

// It has no ID, but something answers at this address of the SMBus. By my own experimentation, that address isn't used
// by the Xbox: offset 0 will return either 0xff or an error. Any other value will be assumed coming from the (encrypted?)
// X3 eeprom.
// More tests will be needed to verify and confirm this theory.
// Tests have been done on NTSC-U 1.0 and 1.6(a) Xboxes so far.
static bool isXecuter3Found(void) {
    const uint32_t value = i2cReadByte(X3_EEPROM_ADDRESS, 0x0);

    debugSPIPrint(DEBUG_HW_ID, "Probing for X3 EEprom. Result: 0x%08X\n", value);
    return value != 0xff && value != ERR_I2C_ERROR_BUS && value != ERR_I2C_ERROR_TIMEOUT;
}

void identifyModchipHardware(void) {
    bool    isModchipFlash;
    uint8_t id;

    isPreEditionFound = false;
    currentFlashBank  = FlashBank_OSBank; // Until one is selected in the flash menu

    if (identifyXenium() || identifyModxo()) {
        return;
    }

    // If it's the flash chip of an XBlast, we booted from it. Otherwise we booted from the TSOP.
    // Has to be done before modchipId is set. Otherwise the modchip's OS bank gets selected even if we booted
    // from TSOP, and the state of the A19 line is lost.
    isModchipFlash = isFlashFound(0xBF, 0x5B); // SST49LF080A
    id             = ReadFromIO(MODCHIP_ID_REG);
    debugSPIPrint(DEBUG_HW_ID, "Modchip hardware ID is: 0x%02X, booted from it: %u\n", id, isModchipFlash);

    if (id == MODCHIP_ID_V1 || id == MODCHIP_ID_V1_PRE_EDITION) {
        modchipId = isModchipFlash ? MODCHIP_ID_V1 : MODCHIP_ID_V1_TSOP;
        if (id == MODCHIP_ID_V1_PRE_EDITION) { // Has the same functions
            isPreEditionFound = true;
        }
    } else if (id == MODCHIP_ID_XT) {
        modchipId = isModchipFlash ? MODCHIP_ID_XT : MODCHIP_ID_XT_TSOP;
    } else {
        if (isSmartXX(id)) {
            modchipId = id;
        } else if (isXecuter3Found()) {
            modchipId = MODCHIP_ID_X3;
        } else {
            modchipId = MODCHIP_ID_UNKNOWN;
        }
        TSOPRecoveryMode = 0; // Whatever happens, it's not possible to recover TSOP on other modchips.
        debugSPIPrint(DEBUG_HW_ID, "No XBlast detected. Modchip ID: 0x%04X\n", modchipId);
        return;
    }

    if (isModchipFlash) {
        switchOSBank(FlashBank_OSBank);
    } else {
        WriteToIO(XODUS_CONTROL, RELEASED0); // Make sure D0/A15 is not grounded.
    }
    if (isPureXBlast()) {
        readModchipPins();
    }
    debugSPIPrint(DEBUG_HW_ID, "XBlast detected on LPC bus. Modchip ID: 0x%04X\n", modchipId);
}

void identifyXboxHardware(void) {
    uint32_t ebx, ecx, edx;

    // We look how much memory we have ..
    BootDetectMemorySize();
    debugSPIPrint(DEBUG_HW_ID, "Detected RAM size : %uMB.\n", xbox_ram);

    cpuSpeed = getCPUFreq();
    cpuid(1, &cpuSignature, &ebx, &ecx, &edx);
    debugSPIPrint(DEBUG_HW_ID, "CPUID: 0x%03X, platform: 0x%02X, microcode: 0x%X.\n", cpuSignature, getCPUPlatformMask(), getMicrocodeRevision());

    mbVersion = detectMotherboardRevision();
    debugSPIPrint(DEBUG_HW_ID, "Xbox motherboad rev: %s.\n", xbox_mb_rev[mbVersion]);

    // MCPX revision is the PCI revision ID of the LPC bridge.
    // Known values: 0xB2 (1.0), 0xD4 (1.1 to 1.4), 0xD5 (1.6).
    mcpxRevision = PciReadByte(BUS_0, DEV_ISA_BRIDGE, PCI_REVISION);

    // GPU revision is the stepping, low byte of NV_PMC_BOOT_0.
    // Known values: 0xA3 (1.0 to 1.4), 0xD3 (1.6).
    gpuRevision  = gpuRead(PMC_VERSION) & 0xFF;
    debugSPIPrint(DEBUG_HW_ID, "MCPX rev: 0x%02X, GPU rev: 0x%02X.\n", mcpxRevision, gpuRevision);
}

bool isXBlastOnTSOP(void) {
    return modchipId == MODCHIP_ID_V1_TSOP ||
           modchipId == MODCHIP_ID_XT_TSOP;
}

bool isXBlastOnLPC(void) {
    return modchipId == MODCHIP_ID_V1 ||
           modchipId == MODCHIP_ID_XT;
}

bool isXBlastCompatible(void) {
    return isXBlastOnLPC() ||
           isXBlastOnTSOP();
}

bool isPureXBlast(void) {
    return modchipId == MODCHIP_ID_V1 ||
           modchipId == MODCHIP_ID_V1_TSOP;
}

bool isPreEdition(void) {
    return isPreEditionFound;
}

bool isLCDSupported(void) {
    return isPureXBlast() ||
           isSmartXX(modchipId) ||
           isXecuter3() ||
           isModxo();
}

bool isXecuter3(void) {
    return modchipId == MODCHIP_ID_X3;
}

bool isXenium(void) {
    return modchipId == MODCHIP_ID_XENIUM;
}

bool isModxo(void) {
    return modchipId == MODCHIP_ID_MODXO;
}

uint16_t getModchipId(void) {
    return modchipId;
}

bool areSettingsInFlash(void) {
    if (isXenium()) {
        return Xenium_canSaveSettings();
    }
    if (isModxo()) {
        return Modxo_canSaveSettings();
    }
    return isXBE() == false || isXBlastOnLPC();
}

bool isXBE(void) {
    return (start_mode == XBE);
}

bool isLCDContrastSupport(void) {
    return isLCDSupported() && isXecuter3() == false && modchipId != MODCHIP_ID_XXOPX;
}

bool isFrostySupport(void) {
    return (video_encoder == ENCODER_CONEXANT);
}

const char* getModchipName(void) {
    switch (modchipId) {
    case MODCHIP_ID_V1:
        return isPreEdition() ? "XBlast Lite V1 Pre-Edition" : "XBlast Lite V1";
    case MODCHIP_ID_XT:
        return "Aladdin XBlast";
    case MODCHIP_ID_XX1:
    case MODCHIP_ID_XX2:
        return "SmartXX V1/V2";
    case MODCHIP_ID_XXOPX:
        return "SmartXX LT OPX";
    case MODCHIP_ID_XX3:
        return "SmartXX V3";
    case MODCHIP_ID_X3:
        return "Xecuter 3";
    case MODCHIP_ID_XENIUM:
        return "Xenium";
    case MODCHIP_ID_MODXO:
        return "Modxo";
    }
    return "Unsupported modchip";
}

uint16_t getCPUSPeedInMHz(void) {
    return cpuSpeed;
}

uint32_t getCPUSignature(void) {
    return cpuSignature;
}

XboxMotherboardRevision getMotherboardRevision(void) {
    return mbVersion;
}

const char* getMotherboardRevisionString(void) {
    return xbox_mb_rev[getMotherboardRevision()];
}

uint8_t getMCPXRevision(void) {
    return mcpxRevision;
}

uint8_t getGPURevision(void) {
    return gpuRevision;
}

bool isTSOPSplitCapable(void) {
#if defined(DEV_FEATURES) || defined(CUSTOM_TSOP)
    return isPureXBlast();
#else
    return isPureXBlast() && (mbVersion == XboxMotherboardRevision_1_1 ||
                              mbVersion == XboxMotherboardRevision_1_0);
#endif
}
