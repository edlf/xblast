// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * HardwareIdentifier.h
 *
 *  Created on: Jan 3, 2017
 *      Author: cromwelldev
 */

#ifndef XBLAST_HARDWAREIDENTIFIER_H_
#define XBLAST_HARDWAREIDENTIFIER_H_

#include <stdbool.h>
#include <stdint.h>

// Xbox motherboard revision enum.
typedef enum {
    XboxMotherboardRevision_DEVKIT   = 0x00, // Includes a bunch of revisions
    XboxMotherboardRevision_DEBUGKIT = 0x01, // 2 known version ID
    XboxMotherboardRevision_1_0      = 0x02, // 1.0
    XboxMotherboardRevision_1_1      = 0x03, // 1.1
    XboxMotherboardRevision_1_2      = 0x04, // 1.2/1.3
    XboxMotherboardRevision_1_4      = 0x05, // 1.4/1.5
    XboxMotherboardRevision_1_6      = 0x06, // 1.6/1.6b
    XboxMotherboardRevision_UNKNOWN  = 0x07  // dafuk?
} XboxMotherboardRevision;

// What the user can pick. Saved in flash: new ones go at the end.
typedef enum {
    ModchipChoice_Auto,
    ModchipChoice_Xenium,
    ModchipChoice_Modxo,
    ModchipChoice_XBlast,
    ModchipChoice_Aladdin,
    ModchipChoice_SmartXX,
    ModchipChoice_SmartXXOPX,
    ModchipChoice_SmartXX3,
    ModchipChoice_Xecuter3,
    ModchipChoice_Other, // Not one of these
    ModchipChoice_COUNT
} ModchipChoice;

// Uses the choice that's saved in the bank we were started from, if any
void                    identifyModchipHardware(void);

// Once the settings are read, they can come from somewhere else. Returns true if the modchip was identified again.
// A choice is only for what can't be detected for sure: writing to the banks of the wrong modchip would erase XBlast OS. It isn't
// used if the modchip has proven to be another one, or if its banks can't be selected.
bool                    useModchipChoice(uint8_t choice);
const char*             getModchipChoiceName(uint8_t choice); // Same in xblast.cfg. NULL if it's not a valid value.
uint8_t                 getTriedModchipChoice(void);          // The one this start was made with, also if it couldn't be used
bool                    isModchipChoiceUsed(uint8_t choice);  // If it's what we have. Always true for ModchipChoice_Auto.

void                    identifyXboxHardware(void);

bool                    isXBlastOnLPC(void);      // The console started from an XBlast
bool                    isXBlastOnTSOP(void);     // It has an XBlast, but started from the TSOP
bool                    isXBlastCompatible(void); // Any of these two

bool                    isPureXBlast(void); // XBlast Lite V1, not the Aladdin
bool                    isPreEdition(void); // The special one of the XBlast Lite V1
bool                    isLCDSupported(void);
bool                    isXecuter3(void);
bool                    isXenium(void);
bool                    isModxo(void);
uint16_t                getModchipId(void); // MODCHIP_ID_. To check for one, use the functions above.

// If not, they are only read from xblast.cfg on the HDD.
bool                    areSettingsInFlash(void);
bool                    isXBE(void);
bool                    isLCDContrastSupport(void);
bool                    isFrostySupport(void);
const char*             getModchipName(void);

uint16_t                getCPUSPeedInMHz(void);
uint32_t                getCPUSignature(void); // Family, model and stepping, from CPUID
XboxMotherboardRevision getMotherboardRevision(void);
const char*             getMotherboardRevisionString(void);
uint8_t                 getMCPXRevision(void);
uint8_t                 getGPURevision(void);
bool                    isTSOPSplitCapable(void);

#endif /* XBLAST_HARDWAREIDENTIFIER_H_ */
