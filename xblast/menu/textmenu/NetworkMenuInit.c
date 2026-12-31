// SPDX-License-Identifier: GPL-2.0-or-later

#include "MenuInits.h"
#include "NetworkMenuActions.h"
#include "string.h"
#include "xblast/settings/xblastSettingsDefs.h"

static void addAddress(TEXTMENU* menu, const char* caption, const uint8_t address[4], void (*edit)(void*)) {
    char value[20];

    sprintf(value, "%u.%u.%u.%u", address[0], address[1], address[2], address[3]);
    addMenuSetting(menu, caption, value, edit, NULL, NULL);
}

TEXTMENU* NetworkMenuInit(void) {
    TEXTMENU* menuPtr       = newTextMenu("Network Settings Menu");

    menuPtr->hasValueColumn = true;
    addMenuToggle(menuPtr, "Connect at startup ", xblastSettings.OSsettings.enableNetwork, toggleNetwork);
    addMenuToggle(menuPtr, "Use DHCP ", xblastSettings.OSsettings.useDHCP, toggleUseDHCP);
    addMenuToggle(menuPtr, "Check for IP conflicts ", xblastSettings.OSsettings.checkIPConflict, toggleIPConflictCheck);
    addAddress(menuPtr, "Static IP ", xblastSettings.OSsettings.staticIP, editStaticIP);
    addAddress(menuPtr, "Static Mask ", xblastSettings.OSsettings.staticMask, editStaticMask);
    addAddress(menuPtr, "Static Gateway ", xblastSettings.OSsettings.staticGateway, editStaticGateway);
    addAddress(menuPtr, "Static DNS1 ", xblastSettings.OSsettings.staticDNS1, editStaticDNS1);
    addAddress(menuPtr, "Static DNS2 ", xblastSettings.OSsettings.staticDNS2, editStaticDNS2);

    return menuPtr;
}
