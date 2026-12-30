// SPDX-License-Identifier: GPL-2.0-or-later

#include "MenuInits.h"
#include "ModchipMenuActions.h"
#include "ModchipRegisters.h"
#include "ToolsMenuActions.h"
#include "config.h"
#include "string.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/modchip/ModchipBanks.h"
#include "xblast/settings/xblastSettings.h"

// Quickboot and the like only matter when there is a modchip to save them to.
static bool canEditModchipSettings(void) {
    return hasModchipBanks() && areSettingsInFlash();
}

// Only for motherboards 1.0/1.1, with TSOP split enabled.
static bool canForceTSOPBank(void) {
    return isTSOPSplitCapable() && xblastSettings.OSsettings.TSOPcontrol;
}

bool hasBootSettings(void) {
    return canEditModchipSettings() || canForceTSOPBank();
}

static void addForcedBank(TEXTMENU* menu) {
    addMenuSetting(menu, "TSOP recover force bank ", getForcedBankText(), nextA19controlModBootValue, prevA19controlModBootValue, nextA19controlModBootValue);
}

static void addTSOPhide(TEXTMENU* menu) {
    addMenuToggle(menu, "Hide TSOP boot icon ", xblastSettings.OSsettings.TSOPhide, toggleTSOPhide);
}

static TEXTMENU* newBootSettingsMenu(void) {
    TEXTMENU* menuPtr = newTextMenu("Boot settings");
    char      value[20];

    menuPtr->hasValueColumn = true;

    if (canEditModchipSettings() == false) {
        if (canForceTSOPBank()) {
            addForcedBank(menuPtr);
        }
        return menuPtr;
    }

    sprintf(value, "%ds", xblastSettings.OSsettings.bootTimeout);
    addMenuSlider(menuPtr, "Idle timeout ", value, decrementbootTimeout, incrementbootTimeout);
    addMenuToggle(menuPtr, "Quickboot ", xblastSettings.OSsettings.Quickboot, toggleQuickboot);
    addMenuSetting(menuPtr, "Power button boot ", getBankName(xblastSettings.OSsettings.activeBank), incrementActiveBank, decrementActiveBank, incrementActiveBank);
    addMenuSetting(menuPtr, "Eject button boot ", getBankName(xblastSettings.OSsettings.altBank), incrementAltBank, decrementAltBank, incrementAltBank);

    if (isTSOPSplitCapable()) {
        addMenuItem(menuPtr, "TSOP", TSOPMenuDynamic, NULL);
    } else {
        addTSOPhide(menuPtr);
    }

    if (hasUserBanks()) {
        // Its banks have no custom names
        addMenuItemWithValue(menuPtr, "TSOP BIOS name", editBIOSName, FlashBank_FullTSOPBank);
    } else {
        addMenuItem(menuPtr, "BIOS names", BIOSNamesMenuDynamic, NULL);
    }
    addMenuItem(menuPtr, "Reset all settings", resetSettings, NULL);

    return menuPtr;
}

// Opened again when TSOP control changes, that can also change the banks to boot.
void BootSettingsMenuDynamic(void* unused) {
    uint8_t oldTSOPcontrol;

    do {
        oldTSOPcontrol = xblastSettings.OSsettings.TSOPcontrol;
        ResetDrawChildTextMenu(newBootSettingsMenu());
    } while (oldTSOPcontrol != xblastSettings.OSsettings.TSOPcontrol);
}

static TEXTMENU* newTSOPMenu(void) {
    TEXTMENU* menuPtr       = newTextMenu("TSOP");

    menuPtr->hasValueColumn = true;
    addMenuToggle(menuPtr, "Control Xbox TSOP ", xblastSettings.OSsettings.TSOPcontrol, toggleTSOPcontrol);
    addTSOPhide(menuPtr);
    if (canForceTSOPBank()) {
        addForcedBank(menuPtr);
    }
    /*
    // TSOP recovery entries. Do not show if already in TSOP recovery
    if ((isXBE() == false || getModchipId() == MODCHIP_ID_V1) && !TSOPRecoveryMode) {
        addMenuItem(menuPtr, "TSOP Recovery", TSOPRecoveryReboot, NULL);
    }
    */

    return menuPtr;
}

void TSOPMenuDynamic(void* unused) {
    const uint8_t firstTSOPcontrol = xblastSettings.OSsettings.TSOPcontrol;
    uint8_t       oldTSOPcontrol;

    do {
        oldTSOPcontrol = xblastSettings.OSsettings.TSOPcontrol;
        ResetDrawChildTextMenu(newTSOPMenu());
    } while (oldTSOPcontrol != xblastSettings.OSsettings.TSOPcontrol);

    if (firstTSOPcontrol != xblastSettings.OSsettings.TSOPcontrol) {
        breakOutOfMenu = 1; // BootSettingsMenuDynamic opens a new menu
    }
}

void BIOSNamesMenuDynamic(void* unused) {
    TEXTMENU* menuPtr = newTextMenu("BIOS names");

    addMenuItemWithValue(menuPtr, "Bank0 (512KB)", editBIOSName, FlashBank_512Bank);
    addMenuItemWithValue(menuPtr, "Bank1 (256KB)", editBIOSName, FlashBank_256Bank);
    if (xblastSettings.OSsettings.TSOPcontrol) {
        addMenuItemWithValue(menuPtr, "TSOP bank0", editBIOSName, FlashBank_SplitTSOP0Bank);
        addMenuItemWithValue(menuPtr, "TSOP bank1", editBIOSName, FlashBank_SplitTSOP1Bank);
    } else {
        addMenuItemWithValue(menuPtr, "TSOP", editBIOSName, FlashBank_FullTSOPBank);
    }

    ResetDrawChildTextMenu(menuPtr);
}
