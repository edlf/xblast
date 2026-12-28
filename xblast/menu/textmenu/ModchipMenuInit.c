#include "MenuInits.h"
#include "ModchipMenuActions.h"
#include "boot.h"
#include "config.h"
#include "lpcmod_v1.h"
#include "string.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/settings/xblastSettings.h"

TEXTMENU *ModchipMenuInit(void) {
    TEXTMENU               *menuPtr = newTextMenu("XBlast settings");
    BankSelectCommonParams *customParams;
    TEXTMENUITEM           *itemPtr;
    char                    value[20];

    if (isXBlastOnLPC() == false && (isXenium() == false || isXBE())) {
        addMenuItem(menuPtr, "Reboot from Modchip", NULL, NULL)->noSelect     = NOSELECTERROR;
        addMenuItem(menuPtr, "to edit these settings.", NULL, NULL)->noSelect = NOSELECTERROR;
        return menuPtr;
    }

    if (isXenium() && areSettingsInFlash() == false) {
        addMenuItem(menuPtr, "Not saved in this bank.", NULL, NULL)->noSelect    = NOSELECTERROR;
        addMenuItem(menuPtr, "Use C:\\XBlast\\xblast.cfg", NULL, NULL)->noSelect = NOSELECTERROR;
        return menuPtr;
    }

    customParams = malloc(sizeof(BankSelectCommonParams));

    sprintf(value, "%ds", LPCmodSettings.OSsettings.bootTimeout);
    addMenuSlider(menuPtr, "Idle timeout : ", value, decrementbootTimeout, incrementbootTimeout);
    addMenuToggle(menuPtr, "Quickboot : ", LPCmodSettings.OSsettings.Quickboot, toggleQuickboot);

    itemPtr                      = addMenuSetting(menuPtr, "Power button boot : ", getSpecialSettingString(SpecialSettingsPtrArrayIndexName_ActiveBank, LPCmodSettings.OSsettings.activeBank), incrementActiveBank, decrementActiveBank, incrementActiveBank);
    customParams->powerButString = itemPtr->szParameter;

    itemPtr                      = addMenuSetting(menuPtr, "Eject button boot : ", getSpecialSettingString(SpecialSettingsPtrArrayIndexName_AltBank, LPCmodSettings.OSsettings.altBank), incrementAltBank, incrementAltBank, incrementAltBank);
    customParams->ejectButString = itemPtr->szParameter;

    if (isPureXBlast() && isTSOPSplitCapable()) {
        // Don't show this when Xbox motherboard is not 1.0/1.1.
        itemPtr                         = addMenuToggle(menuPtr, "Control Xbox TSOP : ", LPCmodSettings.OSsettings.TSOPcontrol, toggleTSOPcontrol);
        customParams->tsopControlString = itemPtr->szParameter;
        // Changes the other entries too
        itemPtr->functionDataPtr        = customParams;
        itemPtr->functionLeftDataPtr    = customParams;
        itemPtr->functionRightDataPtr   = customParams;
    }

    addMenuToggle(menuPtr, "Hide TSOP boot icon : ", LPCmodSettings.OSsettings.TSOPhide, toggleTSOPhide);

    if (isXenium()) {
        // Its banks have no custom names
        addMenuItemWithValue(menuPtr, "TSOP BIOS name", editBIOSName, FlashBank_FullTSOPBank);
        addMenuItem(menuPtr, "Reset all settings", resetSettings, NULL);
        return menuPtr;
    }

    addMenuItemWithValue(menuPtr, "Bank0(512KB) BIOS name", editBIOSName, FlashBank_512Bank);
    customParams->bank256ItemPtr   = addMenuItemWithValue(menuPtr, "Bank1(256KB) BIOS name", editBIOSName, FlashBank_256Bank);
    customParams->tsopBank0ItemPtr = addMenuItemWithValue(menuPtr, "TSOP bank0 name", editBIOSName, FlashBank_SplitTSOP0Bank);
    customParams->tsopBank1ItemPtr = addMenuItemWithValue(menuPtr, "TSOP bank1 name", editBIOSName, FlashBank_SplitTSOP1Bank);
    customParams->tsopFullItemPtr  = addMenuItemWithValue(menuPtr, "TSOP BIOS name", editBIOSName, FlashBank_FullTSOPBank);
    customParams->resetAllItemPtr  = addMenuItem(menuPtr, "Reset all settings", resetSettings, NULL);
    reorderTSOPNameMenuEntries(customParams);

    return menuPtr;
}
