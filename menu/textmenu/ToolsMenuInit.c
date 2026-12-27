/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#include "BootIde.h"
#include "MenuInits.h"
#include "RamTestMenuActions.h"
#include "ToolsMenuActions.h"
#include "lib/LPCMod/BootLPCMod.h"
#include "lpcmod_v1.h"
#include "string.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/settings/xblastSettingsDefs.h"


static const char *getForcedBankText(void) {
    switch (A19controlModBoot) {
    case BNKTSOPSPLIT0:
        return "Bank0";
    case BNKTSOPSPLIT1:
        return "Bank1";
    default:
        return "No";
    }
}

TEXTMENU *ToolsMenuInit(void) {
    TEXTMENU *menuPtr = newTextMenu("Tools");

    if (isXBE() == false || isXBlastOnLPC()) {
        saveEEPROMPtr    = addMenuItem(menuPtr, "Save EEPROM to modchip", saveEEPromToFlash, NULL);
        restoreEEPROMPtr = addMenuItem(menuPtr, "Restore EEPROM from modchip", restoreEEPromFromFlash, NULL);
#ifdef DEV_FEATURES
        eraseEEPROMPtr = addMenuItem(menuPtr, "Erase EEPROM from modchip", eraseEEPromFromFlash, NULL);
#endif
    }

    // Dangerous stuff is going on in there.
    editEEPROMPtr = addMenuItem(menuPtr, "Edit EEPROM content", warningDisplayEepromEditMenu, NULL);

    // Not before the entry above, its links are changed when there is no EEPROM backup on the modchip.
    if (tsaHarddiskInfo[0].m_fDriveExists && tsaHarddiskInfo[0].m_fAtapi == 0) {
        addMenuItem(menuPtr, "Dump EEPROM to HDD", dumpEEPROMToHDD, NULL);
    }

    // Wipe EEPROM section that holds non-vital data.
    addMenuItem(menuPtr, "Reset system settings", wipeEEPromUserSettings, NULL);

    addMenuItem(menuPtr, "Full RAM test (needs reboot)", showFullRamTest, NULL);
    addMenuItem(menuPtr, "128MB RAM test", showMemTest, NULL);
    addMenuItem(menuPtr, "256MB RAM test", showMemTest256, NULL);

    // Don't show this when Xbox motherboard is not 1.0/1.1 or TSOP split is not enabled.
    if (isTSOPSplitCapable() && LPCmodSettings.OSsettings.TSOPcontrol) {
        addMenuSetting(menuPtr, "TSOP recover force bank : ", getForcedBankText(), nextA19controlModBootValue, prevA19controlModBootValue, nextA19controlModBootValue);
    }
    /*
    // TSOP recovery entries. Do not show if already in TSOP recovery
    if ((isXBE() == false || fHasHardware == SYSCON_ID_V1) && !TSOPRecoveryMode) {
        addMenuItem(menuPtr, "TSOP Recovery", TSOPRecoveryReboot, NULL);
    }
    */
#ifdef DEV_FEATURES
    addMenuItem(menuPtr, "Save C:\\xblast.cfg", saveXBlastcfg, NULL);
#endif
    addMenuItem(menuPtr, "Load C:\\xblast.cfg", loadXBlastcfg, NULL);
    addMenuItem(menuPtr, "XBlast scripts", XBlastScriptMenuDynamic, NULL);
#ifdef DEV_FEATURES
    addMenuItem(menuPtr, "Developer tools", DrawChildTextMenu, DeveloperMenuInit());
#endif

    // The backup entries don't exist without a modchip to save to.
    if (saveEEPROMPtr != NULL && EepromSanityCheck(&LPCmodSettings.bakeeprom) == EEPROM_EncryptInvalid) {
        saveEEPROMPtr->nextMenuItem     = editEEPROMPtr;
        editEEPROMPtr->previousMenuItem = saveEEPROMPtr;
    }

    return menuPtr;
}
