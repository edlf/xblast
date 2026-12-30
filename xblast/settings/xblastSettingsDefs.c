// SPDX-License-Identifier: GPL-2.0-or-later

#include "xblastSettingsDefs.h"
#include <stddef.h>

_LPCmodSettings   LPCmodSettings;
_LPCmodSettings   LPCmodSettingsOrigFromFlash;

const SettingInfo settingInfos[] = {
    {          "quickboot=",    SettingKind_Number, offsetof(_LPCmodSettings,              OSsettings.Quickboot)},
    {        "tsopcontrol=",    SettingKind_Number, offsetof(_LPCmodSettings,            OSsettings.TSOPcontrol)},
    {           "tsophide=",    SettingKind_Number, offsetof(_LPCmodSettings,               OSsettings.TSOPhide)},
    {      "runbankscript=",    SettingKind_Number, offsetof(_LPCmodSettings,          OSsettings.runBankScript)},
    {      "runbootscript=",    SettingKind_Number, offsetof(_LPCmodSettings,          OSsettings.runBootScript)},
    {      "enablenetwork=",    SettingKind_Number, offsetof(_LPCmodSettings,          OSsettings.enableNetwork)},
    {            "usedhcp=",    SettingKind_Number, offsetof(_LPCmodSettings,                OSsettings.useDHCP)},
    {          "enablevga=",    SettingKind_Number, offsetof(_LPCmodSettings,              OSsettings.enableVGA)},
    {           "enable5v=",    SettingKind_Number, offsetof(_LPCmodSettings,              LCDsettings.enable5V)},
    {     "displaybootmsg=",    SettingKind_Number, offsetof(_LPCmodSettings,        LCDsettings.displayMsgBoot)},
    {     "customtextboot=",    SettingKind_Number, offsetof(_LPCmodSettings,        LCDsettings.customTextBoot)},
    {"displaybiosnameboot=",    SettingKind_Number, offsetof(_LPCmodSettings,   LCDsettings.displayBIOSNameBoot)},
    {            "useudma=",    SettingKind_Number, offsetof(_LPCmodSettings,                OSsettings.useUDMA)},
    {         "colortheme=",     SettingKind_Theme, offsetof(_LPCmodSettings,                  OSsettings.theme)},
    {           "fanspeed=",    SettingKind_Number, offsetof(_LPCmodSettings,               OSsettings.fanSpeed)},
    {        "boottimeout=",    SettingKind_Number, offsetof(_LPCmodSettings,            OSsettings.bootTimeout)},
    {            "nblines=",    SettingKind_Number, offsetof(_LPCmodSettings,               LCDsettings.nbLines)},
    {         "linelength=",    SettingKind_Number, offsetof(_LPCmodSettings,            LCDsettings.lineLength)},
    {          "backlight=",    SettingKind_Number, offsetof(_LPCmodSettings,             LCDsettings.backlight)},
    {           "contrast=",    SettingKind_Number, offsetof(_LPCmodSettings,              LCDsettings.contrast)},
    {           "staticip=", SettingKind_IPAddress, offsetof(_LPCmodSettings,               OSsettings.staticIP)},
    {      "staticgateway=", SettingKind_IPAddress, offsetof(_LPCmodSettings,          OSsettings.staticGateway)},
    {         "staticmask=", SettingKind_IPAddress, offsetof(_LPCmodSettings,             OSsettings.staticMask)},
    {         "staticdns1=", SettingKind_IPAddress, offsetof(_LPCmodSettings,             OSsettings.staticDNS1)},
    {         "staticdns2=", SettingKind_IPAddress, offsetof(_LPCmodSettings,             OSsettings.staticDNS2)},
    {          "512kbname=",      SettingKind_Text, offsetof(_LPCmodSettings,        OSsettings.biosName512Bank)},
    {          "256kbname=",      SettingKind_Text, offsetof(_LPCmodSettings,        OSsettings.biosName256Bank)},
    {          "tsop0name=",      SettingKind_Text, offsetof(_LPCmodSettings, OSsettings.biosNameTSOPFullSplit0)},
    {          "tsop1name=",      SettingKind_Text, offsetof(_LPCmodSettings,     OSsettings.biosNameTSOPSplit1)},
    {      "customstring0=",      SettingKind_Text, offsetof(_LPCmodSettings,         LCDsettings.customString0)},
    {      "customstring1=",      SettingKind_Text, offsetof(_LPCmodSettings,         LCDsettings.customString1)},
    {      "customstring2=",      SettingKind_Text, offsetof(_LPCmodSettings,         LCDsettings.customString2)},
    {      "customstring3=",      SettingKind_Text, offsetof(_LPCmodSettings,         LCDsettings.customString3)},
    {         "activebank=",      SettingKind_Bank, offsetof(_LPCmodSettings,             OSsettings.activeBank)},
    {            "altbank=",      SettingKind_Bank, offsetof(_LPCmodSettings,                OSsettings.altBank)},
    {           "ledcolor=",  SettingKind_LEDColor, offsetof(_LPCmodSettings,               OSsettings.LEDColor)},
    {            "lcdtype=",   SettingKind_LCDType, offsetof(_LPCmodSettings,               LCDsettings.lcdType)},
    {         "lcdaddress=",       SettingKind_Hex, offsetof(_LPCmodSettings,            LCDsettings.i2cAddress)},
};

void* getSetting(_LPCmodSettings* settings, int setting) {
    return (uint8_t*)settings + settingInfos[setting].offset;
}
