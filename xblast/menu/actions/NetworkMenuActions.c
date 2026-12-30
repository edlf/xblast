// SPDX-License-Identifier: GPL-2.0-or-later

#include "NetworkMenuActions.h"
#include "TextMenu.h"
#include "string.h"
#include "xblast/menu/misc/OnScreenKeyboard.h"
#include "xblast/settings/xblastSettingsDefs.h"

static void editAddress(uint8_t address[4], char* itemStr);

void        toggleUseDHCP(void* itemStr) {
    (LPCmodSettings.OSsettings.useDHCP) = (LPCmodSettings.OSsettings.useDHCP) ? 0 : 1;
    setMenuToggleText(itemStr, LPCmodSettings.OSsettings.useDHCP);
}

void editStaticIP(void* itemStr) {
    editAddress(LPCmodSettings.OSsettings.staticIP, itemStr);
}

void editStaticMask(void* itemStr) {
    editAddress(LPCmodSettings.OSsettings.staticMask, itemStr);
}

void editStaticGateway(void* itemStr) {
    editAddress(LPCmodSettings.OSsettings.staticGateway, itemStr);
}

void editStaticDNS1(void* itemStr) {
    editAddress(LPCmodSettings.OSsettings.staticDNS1, itemStr);
}

void editStaticDNS2(void* itemStr) {
    editAddress(LPCmodSettings.OSsettings.staticDNS2, itemStr);
}

static void editAddress(uint8_t address[4], char* itemStr) {
    char text[16];

    sprintf(text, "%u.%u.%u.%u", address[0], address[1], address[2], address[3]);
    OnScreenKeyboard(text, sizeof(text) - 1, 3, IP_KEYPAD);
    if (readIPAddress(address, text)) {
        sprintf(itemStr, "%u.%u.%u.%u", address[0], address[1], address[2], address[3]);
    }
}

bool readIPAddress(uint8_t address[4], const char* text) {
    uint8_t numbers[4];

    for (int i = 0; i < 4; i++) {
        const char end    = i < 3 ? '.' : '\0'; // What comes after this number
        int        number = 0;
        int        digits = 0;

        while (text[digits] >= '0' && text[digits] <= '9') {
            number = number * 10 + text[digits] - '0';
            if (number > 255) {
                return false;
            }
            digits++;
        }
        if (digits == 0 || text[digits] != end) {
            return false;
        }
        numbers[i] = number;
        text += digits + 1;
    }
    memcpy(address, numbers, sizeof(numbers));
    return true;
}
