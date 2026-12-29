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
#include "PciSetup.h"
#include "boot.h"
#include "cpu.h"
#include "encoder.h"
#include "i2c.h"
#include "lpcmod_v1.h"
#include "pci.h"
#include "xblast/modchip/BootLPCMod.h"
#include "xblast/modchip/Xenium.h"
#include <stddef.h>

// Global to hide code when running in XBE without modchip detected.
// TODO: make static to hide
uint16_t                       fHasHardware;
uint8_t                        fSpecialEdition;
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

static bool identifyXenium(void) {
    const OBJECT_FLASH* bootFlash = NULL;

    if (Xenium_isDetected() == false) {
        return false;
    }

    Xenium_init(); // Before the flash chip is used

    // Nothing else answers there, but make sure before using its registers.
    FlashLowLevel_SetByteMode(true);
    Flash_ReadDeviceInfo(&bootFlash);
    if (bootFlash == NULL || bootFlash->flashType.m_bManufacturerId != 0x01 || bootFlash->flashType.m_bDeviceId != 0xc4) {
        debugSPIPrint(DEBUG_HW_ID, "Looks like a Xenium, but its flash chip was NOT detected.\n");
        FlashLowLevel_SetByteMode(false);
        return false;
    }

    debugSPIPrint(DEBUG_HW_ID, "Xenium detected on LPC bus.\n");
    Xenium_selectBank(FlashBank_OSBank); // The bank can't always be read after using the flash chip, until one is selected
    fHasHardware     = MODCHIP_ID_XENIUM;
    TSOPRecoveryMode = 0;
    return true;
}

void identifyModchipHardware(void) {
    const OBJECT_FLASH* bootFlash = NULL;
    fSpecialEdition               = 0;
    currentFlashBank              = FlashBank_OSBank; // Until one is selected in the flash menu

    if (identifyXenium()) {
        return;
    }

    // Check which flash chip is detected by system.
    // Has to be done before fHasHardware is set. Otherwise the modchip's OS bank gets selected even if we booted
    // from TSOP, and the state of the A19 line is lost.
    Flash_ReadDeviceInfo(&bootFlash);

    fHasHardware = LPCMod_HW_rev(); // Will output 0xff if no supported modchip detected.

    if (fHasHardware == 0xff) {
        fHasHardware = MODCHIP_ID_UNKNOWN;
    }
    debugSPIPrint(DEBUG_HW_ID, "Modchip hardware ID is: 0x%04X\n", fHasHardware);

    switch (fHasHardware) {
    case MODCHIP_ID_V1:
        debugSPIPrint(DEBUG_HW_ID, "XBlast Lite V1 detected on LPC bus.\n");
        goto nextStepXBLASTV1;

    case MODCHIP_ID_V1_PRE_EDITION:
        debugSPIPrint(DEBUG_HW_ID, "XBlast Lite V1 Pre detected on LPC bus.\n");
        fSpecialEdition = MODCHIP_ID_V1_PRE_EDITION;
        // Since Pre-Edition is the same device functionality-wise, we just force fHasHardware back to plain V1 to offer same features in OS.
        fHasHardware    = MODCHIP_ID_V1;
    nextStepXBLASTV1:

        if (bootFlash != NULL && bootFlash->flashType.m_bManufacturerId == 0xbf && bootFlash->flashType.m_bDeviceId == 0x5b) { // If we detected a SST49LF080A
            debugSPIPrint(DEBUG_HW_ID, "XBlast Lite V1 flash chip detected. We booted from LPC indeed.\n");
            // Make sure we'll be reading from OS Bank
            switchOSBank(FlashBank_OSBank);
        } else { // SST49LF080A flash chip was NOT detected.
            debugSPIPrint(DEBUG_HW_ID, "XBlast Lite V1 flash chip NOT detected. Assuming we booted from TSOP\n");
            fHasHardware = MODCHIP_ID_V1_TSOP;
            WriteToIO(XODUS_CONTROL, RELEASED0); // Make sure D0/A15 is not grounded.
        }

        LPCMod_ReadIO(NULL);
        debugSPIPrint(DEBUG_HW_ID, "Read XBlast Lite V1 IO status.\n");
        break;

    case MODCHIP_ID_XT:
        debugSPIPrint(DEBUG_HW_ID, "Aladdin XBlast detected on LPC bus.\n");

        if (bootFlash != NULL && bootFlash->flashType.m_bManufacturerId == 0xbf && bootFlash->flashType.m_bDeviceId == 0x5b) { // If we detected a SST49LF080A
            debugSPIPrint(DEBUG_HW_ID, "Aladdin XBlast flash chip detected. We booted from LPC indeed.\n");
            // Make sure we'll be reading from OS Bank
            switchOSBank(FlashBank_OSBank);
        } else { // SST49LF080A flash chip was NOT detected.
            debugSPIPrint(DEBUG_HW_ID, "Aladdin XBlast flash chip NOT detected. Assuming we booted from TSOP\n");
            fHasHardware = MODCHIP_ID_XT_TSOP;
            WriteToIO(XODUS_CONTROL, RELEASED0); // Make sure D0/A15 is not grounded.
        }
        break;

    default:
        debugSPIPrint(DEBUG_HW_ID, "No XBlast OS compatible hardware found.\n");
        uint32_t x3probe = I2CTransmitByteGetReturn(0x51, 0x0); // Xecuter 3 will send out 0xff
        debugSPIPrint(DEBUG_HW_ID, "Probing for X3 EEprom. Result: 0x%08X\n", x3probe);
        if (x3probe != 0xff && x3probe != ERR_I2C_ERROR_BUS && x3probe != ERR_I2C_ERROR_TIMEOUT) // Another (hacky) way to detect is to probe SMBus at addresses
        {
            fHasHardware = MODCHIP_ID_X3;                               // normally unused by the Xbox. By my own experimentation, address
            debugSPIPrint(DEBUG_HW_ID, "Assuming X3 chip detected.\n"); // 0x51 isn't used when X3 is NOT plugged. Then probing the SMBus
        } // offset 0 of address 0x51 will return either 0xff or 0x80000002.
          // Any other value will be assumed coming from the (encrypted?)
          // X3 eeprom and thus instructing the program that a X3 is detected.
          // More tests will be needed to verify and confirm this theory.
          // Tests have been done on NTSC-U 1.0 and 1.6(a) Xboxes so far.
        else {
            fHasHardware = 0; // Unknown device, set to 0 to indicate no known hardware.
        }

        TSOPRecoveryMode = 0; // Whatever happens, it's not possible to recover TSOP on other modchips.
        break;
    }
}

void identifyXboxHardware(void) {
    uint32_t ebx, ecx, edx;

    // We look how much memory we have ..
    BootDetectMemorySize();
    debugSPIPrint(DEBUG_HW_ID, "Detected RAM size : %uMB.\n", xbox_ram);

    cpuSpeed = getCPUFreq();
    cpuid(1, &cpuSignature, &ebx, &ecx, &edx);
    debugSPIPrint(DEBUG_HW_ID, "CPUID: 0x%03X, platform: 0x%02X, microcode: 0x%X.\n", cpuSignature, getCPUPlatformMask(), getMicrocodeRevision());

    mbVersion = I2CGetXboxMBRev();
    debugSPIPrint(DEBUG_HW_ID, "Xbox motherboad rev: %s.\n", xbox_mb_rev[mbVersion]);

    // MCPX revision is the PCI revision ID of the LPC bridge.
    // Known values: 0xB2 (1.0), 0xD4 (1.1 to 1.4), 0xD5 (1.6).
    mcpxRevision = PciReadByte(BUS_0, DEV_ISA_BRIDGE, PCI_REVISION);

    // GPU revision is the stepping, low byte of NV_PMC_BOOT_0.
    // Known values: 0xA3 (1.0 to 1.4), 0xD3 (1.6).
    gpuRevision  = *(volatile uint32_t*)0xFD000000 & 0xFF;
    debugSPIPrint(DEBUG_HW_ID, "MCPX rev: 0x%02X, GPU rev: 0x%02X.\n", mcpxRevision, gpuRevision);
}

bool isXBlastOnTSOP(void) {
    return fHasHardware == MODCHIP_ID_V1_TSOP ||
           fHasHardware == MODCHIP_ID_XT_TSOP;
}

bool isXBlastOnLPC(void) {
    return fHasHardware == MODCHIP_ID_V1 ||
           fHasHardware == MODCHIP_ID_XT;
}

bool isXBlastCompatible(void) {
    return isXBlastOnLPC() ||
           isXBlastOnTSOP();
}

bool isPureXBlast(void) {
    return fHasHardware == MODCHIP_ID_V1 ||
           fHasHardware == MODCHIP_ID_V1_TSOP;
}

bool isLCDSupported(void) {
    return isPureXBlast() ||
           fHasHardware == MODCHIP_ID_XX1 ||
           fHasHardware == MODCHIP_ID_XX2 ||
           fHasHardware == MODCHIP_ID_XXOPX ||
           fHasHardware == MODCHIP_ID_XX3 ||
           fHasHardware == MODCHIP_ID_X3;
}

bool isXecuter3(void) {
    return (fHasHardware == MODCHIP_ID_X3);
}

bool isXenium(void) {
    return (fHasHardware == MODCHIP_ID_XENIUM);
}

bool areSettingsInFlash(void) {
    if (isXenium()) {
        return Xenium_canSaveSettings();
    }
    return isXBE() == false || isXBlastOnLPC();
}

bool isXBE(void) {
    return (start_mode == XBE);
}

bool isLCDContrastSupport(void) {
    return isLCDSupported() && isXecuter3() == false && fHasHardware != MODCHIP_ID_XXOPX;
}

bool isFrostySupport(void) {
    return (video_encoder == ENCODER_CONEXANT);
}

const char* getModchipName(void) {
    switch (fHasHardware) {
    case MODCHIP_ID_V1:
        if (fSpecialEdition == MODCHIP_ID_V1_PRE_EDITION) {
            return "XBlast Lite V1 Pre-Edition";
        }
        return "XBlast Lite V1";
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
