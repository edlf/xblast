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
#include "OSImage.h"
#include "PciSetup.h"
#include "boot.h"
#include "cpu.h"
#include "encoder.h"
#include "gpu.h"
#include "i2c.h"
#include "pci.h"
#include "string.h"
#include "xblast/modchip/ModchipControl.h"
#include "xblast/modchip/Modxo.h"
#include "xblast/modchip/Xenium.h"
#include <stddef.h>

static uint16_t                modchipId; // MODCHIP_ID_
static bool                    isPreEditionFound;
static uint8_t                 triedChoice;        // ModchipChoice, also if it couldn't be used
static bool                    hasProvenUserBanks; // A Xenium or a Modxo was detected, without a choice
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

// The usual chip of a Xenium is from AMD or Spansion. OpenXeniums also have the same one from others: 2MB, with the small sectors at
// the end. It has to be in flashtypes.h.
static bool isXeniumFlashFound(void) {
    return Flash_ReadDeviceInfo() && flashDevice.type.deviceId == 0xC4 && flashDevice.type.size == 2 * 1024 * 1024 && flashDevice.type.kind == FLASH_29XXX;
}

// If it's chosen, only what we need has to work
static bool identifyXenium(bool isChosen) {
    if ((isChosen ? Xenium_hasBankRegister() : Xenium_isDetected()) == false) {
        return false;
    }

    Xenium_init(); // Before the flash chip is used
    FlashLowLevel_SetByteMode(true);
    if (isXeniumFlashFound() == false) {
        debugSPIPrint(DEBUG_HW_ID, "Found a Xenium, but NOT a flash chip that we know. It won't be written.\n");
        Xenium_setFlashUnknown();
    }

    debugSPIPrint(DEBUG_HW_ID, "Xenium detected on LPC bus.\n");
    Xenium_selectBank(FlashBank_OSBank); // The bank can't always be read after using the flash chip, until one is selected
    modchipId        = MODCHIP_ID_XENIUM;
    TSOPRecoveryMode = 0;
    return true;
}

static bool identifyModxo(bool isChosen) {
    if (isChosen == false && Modxo_isDetected() == false) {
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

static bool isXBlast(uint8_t id) {
    return id == MODCHIP_ID_V1 || id == MODCHIP_ID_V1_PRE_EDITION || id == MODCHIP_ID_XT;
}

// For one without a known ID. The end of our image has to disappear with another bank, and come back with ours.
static bool isXBlastBankSelectable(void) {
    const struct BiosIdentifier before = getBiosIdentifierFromFlash();
    struct BiosIdentifier       other, after;

    if (isXBE() || OSImage_isXBlastOS(&before) == false) {
        return false;
    }
    WriteToIO(XBLAST_CONTROL, FlashBank_512Bank);
    other = getBiosIdentifierFromFlash();
    WriteToIO(XBLAST_CONTROL, FlashBank_OSBank);
    after = getBiosIdentifierFromFlash();
    return memcmp(&before, &other, sizeof(before)) != 0 && memcmp(&before, &after, sizeof(before)) == 0;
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

// What's read from the ID register of this one. 0 if it has none.
static uint8_t getChosenId(uint8_t choice) {
    switch (choice) {
    case ModchipChoice_XBlast:
        return MODCHIP_ID_V1;
    case ModchipChoice_Aladdin:
        return MODCHIP_ID_XT;
    case ModchipChoice_SmartXX:
        return MODCHIP_ID_XX2;
    case ModchipChoice_SmartXXOPX:
        return MODCHIP_ID_XXOPX;
    case ModchipChoice_SmartXX3:
        return MODCHIP_ID_XX3;
    default:
        return 0;
    }
}

// Changes what was read from the ID register, if the choice is possible
static uint8_t applyChoice(uint8_t choice, uint8_t id, bool isModchipFlash) {
    const uint8_t chosenId = getChosenId(choice);

    if (isXBlast(chosenId)) {
        if (choice == ModchipChoice_XBlast && id == MODCHIP_ID_V1_PRE_EDITION) {
            return id; // Also an XBlast Lite
        }
        return isXBlast(id) || (isModchipFlash && isXBlastBankSelectable()) ? chosenId : id;
    }
    if (isXBlast(id) && isModchipFlash) {
        return id; // For sure, and its banks would be written as if it was a single one
    }
    return choice == ModchipChoice_Auto ? id : chosenId;
}

// The ones that don't have user banks
static void identifyOtherModchip(uint8_t choice) {
    // If it's the flash chip of an XBlast, we booted from it. Otherwise we booted from the TSOP.
    // Has to be done before modchipId is set. Otherwise the modchip's OS bank gets selected even if we booted
    // from TSOP, and the state of the A19 line is lost.
    const bool isModchipFlash = isFlashFound(0xBF, 0x5B); // SST49LF080A
    uint8_t    id             = ReadFromIO(MODCHIP_ID_REG);

    debugSPIPrint(DEBUG_HW_ID, "Modchip hardware ID is: 0x%02X, booted from it: %u\n", id, isModchipFlash);
    id = applyChoice(choice, id, isModchipFlash);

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
        } else if (choice == ModchipChoice_Xecuter3 || (choice != ModchipChoice_Other && isXecuter3Found())) {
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

// When none is detected for sure
static void identifyWithChoice(uint8_t choice) {
    debugSPIPrint(DEBUG_HW_ID, "Chosen modchip: %u\n", choice);
    triedChoice       = choice;
    isPreEditionFound = false;
    modchipId         = MODCHIP_ID_UNKNOWN;
    FlashLowLevel_SetByteMode(false);

    if (choice == ModchipChoice_Xenium && identifyXenium(true)) {
        return;
    }
    if (choice == ModchipChoice_Modxo && identifyModxo(true)) {
        return;
    }
    identifyOtherModchip(choice);
}

void identifyModchipHardware(void) {
    isPreEditionFound  = false;
    currentFlashBank   = FlashBank_OSBank; // Until one is selected in the flash menu
    triedChoice        = ModchipChoice_Auto;

    hasProvenUserBanks = identifyXenium(false) || identifyModxo(false);
    if (hasProvenUserBanks == false) {
        identifyWithChoice(Flash_readModchipChoice());
    }
}

bool useModchipChoice(uint8_t choice) {
    if (choice == triedChoice) {
        return false;
    }
    if (hasProvenUserBanks) {
        triedChoice = choice;
        return false;
    }
    identifyWithChoice(choice);
    return true;
}

const char* getModchipChoiceName(uint8_t choice) {
    static const char* const names[ModchipChoice_COUNT] = {
        [ModchipChoice_Auto]       = "Auto",
        [ModchipChoice_Xenium]     = "Xenium",
        [ModchipChoice_Modxo]      = "Modxo",
        [ModchipChoice_XBlast]     = "XBlast Lite",
        [ModchipChoice_Aladdin]    = "Aladdin XBlast",
        [ModchipChoice_SmartXX]    = "SmartXX V1/V2",
        [ModchipChoice_SmartXXOPX] = "SmartXX LT OPX",
        [ModchipChoice_SmartXX3]   = "SmartXX V3",
        [ModchipChoice_Xecuter3]   = "Xecuter 3",
        [ModchipChoice_Other]      = "Other",
    };

    return choice < ModchipChoice_COUNT ? names[choice] : NULL;
}

uint8_t getTriedModchipChoice(void) {
    return triedChoice;
}

bool isModchipChoiceUsed(uint8_t choice) {
    switch (choice) {
    case ModchipChoice_Auto:
        return true;
    case ModchipChoice_Xenium:
        return isXenium();
    case ModchipChoice_Modxo:
        return isModxo();
    case ModchipChoice_XBlast:
        return isPureXBlast();
    case ModchipChoice_Aladdin:
        return isXBlastCompatible() && isPureXBlast() == false;
    case ModchipChoice_SmartXX:
        return modchipId == MODCHIP_ID_XX1 || modchipId == MODCHIP_ID_XX2;
    case ModchipChoice_Xecuter3:
        return isXecuter3();
    case ModchipChoice_Other:
        return modchipId == MODCHIP_ID_UNKNOWN;
    default:
        return modchipId == getChosenId(choice);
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
