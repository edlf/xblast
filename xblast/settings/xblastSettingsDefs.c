// SPDX-License-Identifier: GPL-2.0-or-later

#include "xblastSettingsDefs.h"
#include <stddef.h>

XBlastSettings    xblastSettings;
XBlastSettings    savedSettings;

const SettingInfo settingInfos[] = {
    {          "quickboot=",    SettingKind_Number, offsetof(XBlastSettings,              OSsettings.Quickboot)},
    {        "tsopcontrol=",    SettingKind_Number, offsetof(XBlastSettings,            OSsettings.TSOPcontrol)},
    {           "tsophide=",    SettingKind_Number, offsetof(XBlastSettings,               OSsettings.TSOPhide)},
    {      "runbankscript=",    SettingKind_Number, offsetof(XBlastSettings,          OSsettings.runBankScript)},
    {      "runbootscript=",    SettingKind_Number, offsetof(XBlastSettings,          OSsettings.runBootScript)},
    {      "enablenetwork=",    SettingKind_Number, offsetof(XBlastSettings,          OSsettings.enableNetwork)},
    {            "usedhcp=",    SettingKind_Number, offsetof(XBlastSettings,                OSsettings.useDHCP)},
    {    "checkipconflict=",    SettingKind_Number, offsetof(XBlastSettings,        OSsettings.checkIPConflict)},
    {          "enablevga=",    SettingKind_Number, offsetof(XBlastSettings,              OSsettings.enableVGA)},
    {           "enable5v=",    SettingKind_Number, offsetof(XBlastSettings,              LCDsettings.enable5V)},
    {     "displaybootmsg=",    SettingKind_Number, offsetof(XBlastSettings,        LCDsettings.displayMsgBoot)},
    {     "customtextboot=",    SettingKind_Number, offsetof(XBlastSettings,        LCDsettings.customTextBoot)},
    {"displaybiosnameboot=",    SettingKind_Number, offsetof(XBlastSettings,   LCDsettings.displayBIOSNameBoot)},
    {            "useudma=",    SettingKind_Number, offsetof(XBlastSettings,                OSsettings.useUDMA)},
    {        "screensaver=",    SettingKind_Number, offsetof(XBlastSettings,            OSsettings.screenSaver)},
    {         "colortheme=",     SettingKind_Theme, offsetof(XBlastSettings,                  OSsettings.theme)},
    {           "fanspeed=",    SettingKind_Number, offsetof(XBlastSettings,               OSsettings.fanSpeed)},
    {        "boottimeout=",    SettingKind_Number, offsetof(XBlastSettings,            OSsettings.bootTimeout)},
    {            "nblines=",    SettingKind_Number, offsetof(XBlastSettings,               LCDsettings.nbLines)},
    {         "linelength=",    SettingKind_Number, offsetof(XBlastSettings,            LCDsettings.lineLength)},
    {          "backlight=",    SettingKind_Number, offsetof(XBlastSettings,             LCDsettings.backlight)},
    {           "contrast=",    SettingKind_Number, offsetof(XBlastSettings,              LCDsettings.contrast)},
    {           "staticip=", SettingKind_IPAddress, offsetof(XBlastSettings,               OSsettings.staticIP)},
    {      "staticgateway=", SettingKind_IPAddress, offsetof(XBlastSettings,          OSsettings.staticGateway)},
    {         "staticmask=", SettingKind_IPAddress, offsetof(XBlastSettings,             OSsettings.staticMask)},
    {         "staticdns1=", SettingKind_IPAddress, offsetof(XBlastSettings,             OSsettings.staticDNS1)},
    {         "staticdns2=", SettingKind_IPAddress, offsetof(XBlastSettings,             OSsettings.staticDNS2)},
    {          "512kbname=",      SettingKind_Text, offsetof(XBlastSettings,        OSsettings.biosName512Bank)},
    {          "256kbname=",      SettingKind_Text, offsetof(XBlastSettings,        OSsettings.biosName256Bank)},
    {          "tsop0name=",      SettingKind_Text, offsetof(XBlastSettings, OSsettings.biosNameTSOPFullSplit0)},
    {          "tsop1name=",      SettingKind_Text, offsetof(XBlastSettings,     OSsettings.biosNameTSOPSplit1)},
    {      "customstring0=",      SettingKind_Text, offsetof(XBlastSettings,         LCDsettings.customString0)},
    {      "customstring1=",      SettingKind_Text, offsetof(XBlastSettings,         LCDsettings.customString1)},
    {      "customstring2=",      SettingKind_Text, offsetof(XBlastSettings,         LCDsettings.customString2)},
    {      "customstring3=",      SettingKind_Text, offsetof(XBlastSettings,         LCDsettings.customString3)},
    {         "activebank=",      SettingKind_Bank, offsetof(XBlastSettings,             OSsettings.activeBank)},
    {            "altbank=",      SettingKind_Bank, offsetof(XBlastSettings,                OSsettings.altBank)},
    {           "ledcolor=",  SettingKind_LEDColor, offsetof(XBlastSettings,               OSsettings.LEDColor)},
    {            "lcdtype=",   SettingKind_LCDType, offsetof(XBlastSettings,               LCDsettings.lcdType)},
    {            "modchip=",   SettingKind_Modchip, offsetof(XBlastSettings,                OSsettings.modchip)},
    {         "lcdaddress=",       SettingKind_Hex, offsetof(XBlastSettings,            LCDsettings.i2cAddress)},
};

void* getSetting(XBlastSettings* settings, int setting) {
    return (uint8_t*)settings + settingInfos[setting].offset;
}
