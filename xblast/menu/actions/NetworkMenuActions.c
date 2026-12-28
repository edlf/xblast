/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/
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
    if (assertCorrectIPString(address, text)) {
        sprintf(itemStr, "%u.%u.%u.%u", address[0], address[1], address[2], address[3]);
    }
}

uint16_t myAtoi(char* str) {
    uint8_t  i;
    uint16_t res = 0;

    for (i = 0; str[i] != '\0' && str[i] != '.'; ++i) { // Will stop converting if it hit a '.' or the end of the string.
        res = res * 10 + str[i] - '0';
    }

    return res;
}

bool assertCorrectIPString(uint8_t* out, char* in) {
    uint8_t byteOffset = 0, cursorPos = 0, tempAddr[4], countDots = 0, lastDotPos;
    bool    result = false; // Assume not OK.
    while (in[cursorPos] != '\0') {
        if (byteOffset >= 4 && in[cursorPos] == '.') { // Too many fields
            return false;
        }

        if (cursorPos == 0 && in[cursorPos] != '.') { // First byte doesn't have a '.' in before.
            tempAddr[byteOffset++] = (uint8_t)myAtoi(in);
        } else if (in[cursorPos] == '.' && in[cursorPos + 1] != '.' && in[cursorPos + 1] != '\0') { // Others do.
            tempAddr[byteOffset++] = (uint8_t)myAtoi(&in[cursorPos + 1]);
            countDots += 1;
            lastDotPos = cursorPos;
        }
        cursorPos += 1; // First character cannot be a '.'
    }
    if (countDots == 3 && in[lastDotPos + 1] != '\0') {
        out[0] = tempAddr[0];
        out[1] = tempAddr[1];
        out[2] = tempAddr[2];
        out[3] = tempAddr[3];
        result = true;
    } else {
        result = false;
    }
    return result;
}
