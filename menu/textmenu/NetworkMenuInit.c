/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#include "MenuInits.h"
#include "NetworkMenuActions.h"
#include "boot.h"
#include "string.h"
#include "xblast/settings/xblastSettingsDefs.h"

static void addAddress(TEXTMENU *menu, const char *caption, const unsigned char address[4], void (*edit)(void *)) {
    char value[20];

    sprintf(value, "%u.%u.%u.%u", address[0], address[1], address[2], address[3]);
    addMenuSetting(menu, caption, value, edit, NULL, NULL);
}

TEXTMENU *NetworkMenuInit(void) {
    TEXTMENU *menuPtr = newTextMenu("Network Settings Menu");

    addMenuToggle(menuPtr, "Use DHCP : ", LPCmodSettings.OSsettings.useDHCP, toggleUseDHCP);
    addAddress(menuPtr, "Static IP : ", LPCmodSettings.OSsettings.staticIP, editStaticIP);
    addAddress(menuPtr, "Static Mask : ", LPCmodSettings.OSsettings.staticMask, editStaticMask);
    addAddress(menuPtr, "Static Gateway : ", LPCmodSettings.OSsettings.staticGateway, editStaticGateway);
    addAddress(menuPtr, "Static DNS1 : ", LPCmodSettings.OSsettings.staticDNS1, editStaticDNS1);
    addAddress(menuPtr, "Static DNS2 : ", LPCmodSettings.OSsettings.staticDNS2, editStaticDNS2);

    return menuPtr;
}
