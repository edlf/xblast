// SPDX-License-Identifier: GPL-2.0-or-later

#include "BootEEPROM.h"
#include "BootFATX.h"
#include "DeveloperMenuActions.h"
#include "LEDMenuActions.h"
#include "ModchipRegisters.h"
#include "SystemMenuActions.h"
#include "damage.h"
#include "fakes.h"
#include "host.h"
#include "string.h"
#include "tests.h"
#include "xblast/menu/Theme.h"
#include "xblast/settings/xblastSettings.h"
#include "xblast/settings/xblastSettingsChangeTracker.h"
#include "xblast/settings/xblastSettingsDefs.h"
#include "xblast/settings/xblastSettingsImportExport.h"
#include <stdlib.h>

static uint32_t countChanges(void) {
    return listSettingsChanges(NULL);
}

static void writeCFGData(const char* data, uint32_t size) {
    FATXPartition* partition = FATXOpenDrive(0, 'C');
    const int      folder    = FATXMakeDir(partition, FATX_ROOT_FAT_CLUSTER, "XBlast");

    CHECK(FATXWriteFile(partition, folder, "xblast.cfg", (const uint8_t*)data, size));
    CloseFATXPartition(partition);
}

static void writeCFG(const char* text) {
    writeCFGData(text, strlen(text));
}

// Like at startup
static bool loadCFG(void) {
    XBlastSettings loaded;

    if (readSettingsFile(&loaded) != 0) {
        return false;
    }
    importNewSettingsFromCFGLoad(&loaded);
    return true;
}

static void testSaveAndLoad(void) {
    XBlastSettings saved;

    startTest("xblast.cfg: what is saved can be loaded");
    resetXbox(MODCHIP_ID_V1, false);
    formatDisk();
    xblastSettings.OSsettings.Quickboot     = 1;
    xblastSettings.OSsettings.fanSpeed      = 46;
    xblastSettings.OSsettings.bootTimeout   = 30;
    xblastSettings.OSsettings.activeBank    = BNK256;
    xblastSettings.OSsettings.staticIP[3]   = 77;
    xblastSettings.OSsettings.staticDNS2[0] = 8;
    xblastSettings.LCDsettings.lcdType      = LCDTYPE_KS0073;
    xblastSettings.LCDsettings.i2cAddress   = 0x3F;
    strcpy(xblastSettings.OSsettings.biosName512Bank, "My BIOS");
    strcpy(xblastSettings.LCDsettings.customString3, "12345678901234567890");
    memcpy(&saved, &xblastSettings, sizeof(saved));
    CHECK(saveSettingsFile() == 0);

    memcpy(&xblastSettings, &savedSettings, sizeof(xblastSettings));
    CHECK(loadCFG());
    CHECK(memcmp(&saved, &xblastSettings, sizeof(saved)) == 0);
    CHECK(xbox.fanSpeed == 46);
}

static void testSettingList(void) {
    startTest("Settings: the list is complete, and none is there twice");
    for (int i = 0; i < SETTING_COUNT; i++) {
        CHECK(settingInfos[i].name != NULL && contains(settingInfos[i].name, "="));
        for (int j = 0; j < i; j++) {
            CHECK(settingInfos[i].offset != settingInfos[j].offset && strcmp(settingInfos[i].name, settingInfos[j].name) != 0);
        }
    }
}

static void testShownSettings(void) {
    startTest("Settings screen of the developer menu: same text as xblast.cfg");
    resetXbox(MODCHIP_ID_V1, false);
    xblastSettings.OSsettings.Quickboot   = 1;
    xblastSettings.OSsettings.staticIP[3] = 77;
    xblastSettings.OSsettings.activeBank  = BNK256;
    xblastSettings.OSsettings.altBank     = FlashBank_Xenium256Bank3;
    xblastSettings.OSsettings.LEDColor    = LED_ORANGE;
    xblastSettings.LCDsettings.lcdType    = 0x55;
    strcpy(xblastSettings.OSsettings.biosName512Bank, "My BIOS");

    clearScreen();
    settingsPrintData(NULL);
    CHECK(contains(screen, "quickboot=1tsopcontrol="));
    CHECK(contains(screen, "\nstaticip=192.168.0.77staticgateway="));
    CHECK(contains(screen, "512kbname=My BIOS\n256kbname="));
    CHECK(contains(screen, "activebank=BNK256\naltbank=BNKXENIUM256_3"));
    CHECK(contains(screen, "ledcolor=Orange") && contains(screen, "\nlcdtype=Error!modchip=Auto\nlcdaddress=0x27"));

    // The longest texts still fit on the screen
    for (int i = 0; i < SETTING_COUNT; i++) {
        if (settingInfos[i].kind == SettingKind_Text) {
            strcpy(getSetting(&xblastSettings, i), "WWWWWWWWWWWWWWWWWWWW");
        } else if (settingInfos[i].kind == SettingKind_IPAddress) {
            memset(getSetting(&xblastSettings, i), 255, 4);
        }
    }
    clearScreen();
    watchedText = "lcdaddress="; // The last one
    settingsPrintData(NULL);
    watchedText = NULL;
    CHECK(watchedTop != 0 && watchedTop + 16 <= 480 - 44); // The footer starts there
}

static void testLoadedFiles(void) {
    char line[400];

    startTest("xblast.cfg: files made by hand");
    resetXbox(MODCHIP_ID_V1, false);
    CHECK(loadCFG() == false); // Not formatted
    formatDisk();
    CHECK(loadCFG() == false); // No file

    writeCFG("# comment\r\n\r\nfanspeed=60\r\nstaticip=10.0.0.9\r\nquickboot=yes");
    CHECK(loadCFG());
    CHECK(xblastSettings.OSsettings.fanSpeed == 60);
    CHECK(xblastSettings.OSsettings.staticIP[0] == 10 && xblastSettings.OSsettings.staticIP[3] == 9);
    CHECK(xblastSettings.OSsettings.Quickboot == 1);
    CHECK(countChanges() == 3); // Anything else kept its value

    memset(line, 'x', sizeof(line) - 1);
    line[sizeof(line) - 1] = '\0';
    strcpy(&line[350], "\nfanspeed=70\n");
    writeCFG(line);
    CHECK(loadCFG());
    CHECK(xblastSettings.OSsettings.fanSpeed == 70);
}

// The one in the main folder, that users copy. Remember to add new settings to it.
static void testExampleFile(void) {
    static char    text[16 * 1024];
    const uint32_t size = hostReadFile("../../xblast.cfg", text, sizeof(text) - 1);
    XBlastSettings defaults, loaded;

    startTest("xblast.cfg: the example has all settings, with their default values");
    text[size] = '\0';
    resetXbox(MODCHIP_ID_V1, false);
    formatDisk();
    writeCFG(text);
    populateSettingsStructWithDefault(&defaults);
    defaults.OSsettings.enableVGA = 0;                     // Not the default when built with VGA=1
    memset(&xblastSettings, 0x55, sizeof(xblastSettings)); // What isn't in the file stays like this
    CHECK(readSettingsFile(&loaded) == CFGResult_OK);
    for (int i = 0; i < SETTING_COUNT; i++) {
        char expected[CFG_LINE_SIZE], line[CFG_LINE_SIZE], name[CFG_LINE_SIZE];

        CHECK(getCFGLine(&defaults, i, expected));
        getCFGLine(&loaded, i, line);
        CHECK(strcmp(line, expected) == 0);
        sprintf(name, "\n%s", settingInfos[i].name); // The whole name, loading also accepts a part of it
        CHECK(contains(text, name));
    }

    startTest("xblast.cfg: the example lists what can be chosen");
    for (int i = 0; i < THEME_COUNT; i++) {
        CHECK(contains(text, getThemeName(i)));
    }
    for (int i = 0; i < ModchipChoice_COUNT; i++) {
        CHECK(contains(text, getModchipChoiceName(i)));
    }
    for (int i = 0; i < LCDTYPE_COUNT; i++) {
        CHECK(contains(text, getLCDTypeName(i)));
    }
    for (int i = LED_OFF; i <= LED_CYCLE; i++) {
        CHECK(contains(text, getLEDColorName(i)));
    }
}

static bool loadText(const char* text) {
    memcpy(&xblastSettings, &savedSettings, sizeof(xblastSettings));
    writeCFG(text);
    return loadCFG();
}

static void testLoadedValues(void) {
    const XBlastSettings* loaded = &xblastSettings;

    startTest("xblast.cfg: what can be written for each kind of setting");
    resetXbox(MODCHIP_ID_V1, false);
    formatDisk();

    savedSettings.OSsettings.useDHCP       = 1;
    savedSettings.OSsettings.enableNetwork = 1;
    CHECK(loadText("quickboot=Yes\nrunbankscript=true\nrunbootscript=1\nenablenetwork=no\nusedhcp=False\n"));
    CHECK(loaded->OSsettings.Quickboot == 1 && loaded->OSsettings.runBankScript == 1 && loaded->OSsettings.runBootScript == 1);
    CHECK(loaded->OSsettings.enableNetwork == 0 && loaded->OSsettings.useDHCP == 0);

    CHECK(loadText("useudma=no\n") && loaded->OSsettings.useUDMA == 0 && countChanges() == 1);
    CHECK(loadText("useudma=5\n") && loaded->OSsettings.useUDMA == 1);
    savedSettings.OSsettings.useUDMA = 0xFF; // Saved by an older version
    CHECK(loadText("fanspeed=20\n") && loaded->OSsettings.useUDMA == 1);
    savedSettings.OSsettings.useUDMA = 1;
    CHECK(loadText("screensaver=no\n") && loaded->OSsettings.screenSaver == 0 && countChanges() == 1);
    savedSettings.OSsettings.screenSaver = 0xFF; // Same here
    CHECK(loadText("fanspeed=20\n") && loaded->OSsettings.screenSaver == 1);
    savedSettings.OSsettings.screenSaver     = 1;
    savedSettings.OSsettings.checkIPConflict = 0xFF; // This one is off
    CHECK(loadText("fanspeed=20\n") && loaded->OSsettings.checkIPConflict == 0);
    savedSettings.OSsettings.checkIPConflict = 0;
    CHECK(loadText("checkipconflict=yes\n") && loaded->OSsettings.checkIPConflict == 1 && countChanges() == 1);
    CHECK(loadText("lcdaddress=0x28\n") && loaded->LCDsettings.i2cAddress == 0x27); // No display can have it

    CHECK(loadText("fanspeed=0x20\nboottimeout=300\ncontrast=\nbacklight=-5\nusedhcp=maybe\n"));
    CHECK(loaded->OSsettings.fanSpeed == 32 && loaded->OSsettings.bootTimeout == 300 - 256);
    CHECK(countChanges() == 2); // The others aren't valid

    CHECK(loadText("staticip=1.2.3.4\nstaticgateway=1.2.3\nstaticmask=a\nstaticdns1=\n"));
    CHECK(memcmp(loaded->OSsettings.staticIP, "\1\2\3\4", 4) == 0 && countChanges() == 1);

    CHECK(loadText("512kbname=A = b\r\n256kbname=1234567890123456789012345\ncustomstring3=\n"));
    CHECK(strcmp(loaded->OSsettings.biosName512Bank, "A = b") == 0);
    CHECK(strcmp(loaded->OSsettings.biosName256Bank, "12345678901234567890") == 0);
    CHECK(loaded->LCDsettings.customString3[0] == '\0');

    CHECK(loadText("activebank=BNK256\naltbank=BNK512\nlcdtype=KS0073\n"));
    CHECK(loaded->OSsettings.activeBank == BNK256 && loaded->OSsettings.altBank == BNK512 && loaded->LCDsettings.lcdType == LCDTYPE_KS0073);
    CHECK(loadText("lcdtype=US2066\nlcdaddress=0x3C\n"));
    CHECK(loaded->LCDsettings.lcdType == LCDTYPE_US2066 && loaded->LCDsettings.i2cAddress == 0x3C);
    CHECK(loadText("activebank=BNK\naltbank=bnk512\nlcdtype=KS\nledcolor=Blue\n"));
    CHECK(countChanges() == 0);
}

static void testIPAddresses(void) {
    static const char* const wrong[] = {"300.1.1.1", "1.1.1.256", "1.2.3.4294967297", ".1.2.3", "1.2.3", "1.2.3.", "1.2.3.4.", "1.2.3.4.5",
                                        "1..2.3", "1.2.3.x", "1.2.3.4 ", "-1.2.3.4", "...", ".", ""};
    const uint8_t*           address = xblastSettings.OSsettings.staticIP;
    char                     line[60];

    startTest("xblast.cfg: IP addresses");
    resetXbox(MODCHIP_ID_V1, false);
    formatDisk();

    CHECK(loadText("staticip=0.0.0.0\n") && memcmp(address, "\0\0\0\0", 4) == 0);
    CHECK(loadText("staticip=255.255.255.255\n") && memcmp(address, "\xFF\xFF\xFF\xFF", 4) == 0);
    CHECK(loadText("staticip=010.020.030.040\n") && memcmp(address, "\x0A\x14\x1E\x28", 4) == 0);

    // The current one stays
    for (int i = 0; i < sizeof(wrong) / sizeof(wrong[0]); i++) {
        sprintf(line, "staticip=%s\n", wrong[i]);
        CHECK(loadText(line));
        if (countChanges() != 0) {
            print("  \"%s\" is accepted\n", wrong[i]);
            CHECK(false);
        }
    }
}

static void testLEDColors(void) {
    static const struct {
        const char* text;
        uint8_t     color;
    } colors[] = {
        {   "Off",    LED_OFF},
        {    "of",    LED_OFF},
        { "Green",  LED_GREEN},
        {     "g",  LED_GREEN},
        {   "RED",    LED_RED},
        {   "red",    LED_RED},
        {"Orange", LED_ORANGE},
        {    "or", LED_ORANGE},
        { "Cycle",  LED_CYCLE},
        {     "c",  LED_CYCLE},
        {     "O",         77}, // Off or orange?
        {      "",         77},
    };
    char text[30];

    startTest("xblast.cfg: LED colors");
    resetXbox(MODCHIP_ID_V1, false);
    formatDisk();
    savedSettings.OSsettings.LEDColor = 77;
    for (int i = 0; i < sizeof(colors) / sizeof(colors[0]); i++) {
        sprintf(text, "ledcolor=%s\n", colors[i].text);
        CHECK(loadText(text));
        CHECK(xblastSettings.OSsettings.LEDColor == colors[i].color);
    }
}

static void testLoadedLines(void) {
    startTest("xblast.cfg: which lines are used");
    resetXbox(MODCHIP_ID_V1, false);
    formatDisk();

    CHECK(loadText("#quickboot=1\n quickboot=1\nQuickboot=1\nunknown=1\n=1\nquick=1\n\n\r\n"));
    CHECK(countChanges() == 0);
    CHECK(loadText("fanspeed=61\nfanspeed=62\n")); // The first one counts
    CHECK(xblastSettings.OSsettings.fanSpeed == 61);
    CHECK(loadText("quickbo=1\nboottime=33\n")); // Short names work
    CHECK(xblastSettings.OSsettings.Quickboot == 1 && xblastSettings.OSsettings.bootTimeout == 33);
    CHECK(loadText("fanspeed=61\nquickboot\n")); // No value
    CHECK(xblastSettings.OSsettings.fanSpeed == 61 && xblastSettings.OSsettings.Quickboot == 0);
}

static void testFanLimits(void) {
    startTest("Fan speed: never too low");
    resetXbox(NO_MODCHIP, true);
    formatDisk();
    writeCFG("fanspeed=0\n");
    CHECK(loadCFG());
    CHECK(xbox.fanSpeed == 10);
    writeCFG("fanspeed=200\n");
    CHECK(loadCFG());
    CHECK(xbox.fanSpeed == 100);

    for (int i = 0; i < 60; i++) {
        char text[10];
        decrementFanSpeed(text);
    }
    CHECK(xbox.fanSpeed == 10);
}

static void testTheme(void) {
    char text[30];

    startTest("Settings: themes");
    resetXbox(MODCHIP_ID_V1, false);
    populateSettingsStructWithDefault(&xblastSettings);
    CHECK(strcmp(getTheme()->name, "Graphite") == 0);
    formatDisk();
    for (int i = 0; i < THEME_COUNT; i++) {
        sprintf(text, "colortheme=%s\n", getThemeName(i));
        CHECK(loadText(text) && xblastSettings.OSsettings.theme == i);
    }

    // The menu goes around at both ends
    xblastSettings.OSsettings.theme = 0;
    previousTheme(text);
    CHECK(xblastSettings.OSsettings.theme == THEME_COUNT - 1 && strcmp(text, "Solarized") == 0);
    nextTheme(text);
    CHECK(xblastSettings.OSsettings.theme == 0 && strcmp(text, "Graphite") == 0);
    nextTheme(text);
    CHECK(xblastSettings.OSsettings.theme == 1 && strcmp(text, "Purple") == 0);

    // Keeps the current one, also with the setting of older versions
    savedSettings.OSsettings.theme = 1;
    CHECK(loadText("colortheme=Something\n") && xblastSettings.OSsettings.theme == 1);
    CHECK(loadText("bgcolor=0\n") && xblastSettings.OSsettings.theme == 1);

    xblastSettings.OSsettings.theme = 0xFF;
    validateSettings(&xblastSettings);
    CHECK(xblastSettings.OSsettings.theme == 0);
}

static void testModchipSetting(void) {
    char text[80];

    startTest("Settings: modchip");
    resetXbox(NO_MODCHIP, false);
    formatDisk();
    useModchipChoice(ModchipChoice_Auto);
    CHECK(xblastSettings.OSsettings.modchip == ModchipChoice_Auto && countChanges() == 0);
    for (int i = 0; i < ModchipChoice_COUNT; i++) {
        sprintf(text, "modchip=%s\n", getModchipChoiceName(i));
        CHECK(loadText(text) && xblastSettings.OSsettings.modchip == i && strlen(getModchipChoiceName(i)) <= SETTING_TEXT_LENGTH);
    }
    CHECK(getModchipChoiceName(ModchipChoice_COUNT) == NULL);
    CHECK(loadText("modchip=Something\n") && countChanges() == 0);

    xblastSettings.OSsettings.modchip = 0xFF; // Saved by an older version
    validateSettings(&xblastSettings);
    CHECK(xblastSettings.OSsettings.modchip == ModchipChoice_Auto);

    // The menu says what is used
    nextModchip(text);
    CHECK(xblastSettings.OSsettings.modchip == ModchipChoice_Xenium && strcmp(text, "Xenium (after a restart)") == 0 && countChanges() == 1);
    previousModchip(text);
    CHECK(strcmp(text, "Auto") == 0);
    previousModchip(text);
    CHECK(strcmp(text, "Other (after a restart)") == 0);
    nextModchip(text);
    CHECK(strcmp(text, "Auto") == 0 && countChanges() == 0);
}

static void testFanSpeedOfSMC(void) {
    startTest("Fan speed: only a change made by the user is one");
    resetXbox(NO_MODCHIP, true);
    xbox.fanSpeed = 36;
    followSMCFanSpeed();
    CHECK(xblastSettings.OSsettings.fanSpeed == 36 && countChanges() == 0);

    xblastSettings.OSsettings.fanSpeed = 50;
    followSMCFanSpeed();
    CHECK(xblastSettings.OSsettings.fanSpeed == 50 && countChanges() == 1);

    // The saved speed is used with a modchip
    resetXbox(MODCHIP_ID_V1, true);
    xbox.fanSpeed = 36;
    followSMCFanSpeed();
    CHECK(xblastSettings.OSsettings.fanSpeed == savedSettings.OSsettings.fanSpeed);
}

static void testLongNames(void) {
    OSSettingsChangeList list = {0};

    startTest("Settings: changes with long names");
    resetXbox(MODCHIP_ID_V1, false);
    strcpy(savedSettings.OSsettings.biosName512Bank, "12345678901234567890");
    strcpy(xblastSettings.OSsettings.biosName512Bank, "ABCDEFGHIJKLMNOPQRST");
    CHECK(listSettingsChanges(&list) == 1);
    CHECK(strcmp(list.firstChangeEntry->changeString, "\"12345678901234567890\" -> \"ABCDEFGHIJKLMNOPQRST\"") == 0);
    clearSettingsChanges(&list);
}

static void testChangeList(void) {
    static const char* const texts[] = {
        "quickboot=",
        "0 -> 1",
        "staticgateway=",
        "\"192.168.0.1\" -> \"192.168.0.254\"",
        "512kbname=",
        "\"Saved\" -> \"New\"",
        "altbank=",
        "\"512KB bank\" -> \"256KB bank 3\"",
        "ledcolor=",
        "\"Green\" -> \"Orange\"",
        "lcdtype=",
        "\"HD44780\" -> \"<NULL>\"",
    };
    OSSettingsChangeList     list = {0};
    OSSettingsChangeEntry_t* change;
    int                      i = 0;

    startTest("Settings: list of the changes, and reverting them");
    resetXbox(MODCHIP_ID_V1, false);
    CHECK(countUncommittedChanges() == 0);

    savedSettings.OSsettings.Quickboot         = 0;
    xblastSettings.OSsettings.Quickboot        = 1;
    savedSettings.OSsettings.staticGateway[3]  = 1;
    xblastSettings.OSsettings.staticGateway[3] = 254;
    savedSettings.OSsettings.altBank           = BNK512;
    xblastSettings.OSsettings.altBank          = FlashBank_Xenium256Bank3;
    savedSettings.OSsettings.LEDColor          = LED_GREEN;
    xblastSettings.OSsettings.LEDColor         = LED_ORANGE;
    savedSettings.LCDsettings.lcdType          = LCDTYPE_HD44780;
    xblastSettings.LCDsettings.lcdType         = 0x55;
    strcpy(savedSettings.OSsettings.biosName512Bank, "Saved");
    strcpy(xblastSettings.OSsettings.biosName512Bank, "A longer name");
    strcpy(xblastSettings.OSsettings.biosName512Bank, "New"); // Leaves the end of the longer one

    CHECK(listSettingsChanges(&list) == 6);
    for (change = list.firstChangeEntry; change != NULL && i < 12; change = change->nextChange, i += 2) {
        CHECK(strcmp(change->label, texts[i]) == 0 && strcmp(change->changeString, texts[i + 1]) == 0);
    }
    CHECK(change == NULL && i == 12);

    xblastSettings.flashScript.scriptSize++;
    xblastSettings.bakeeprom.MACAddress[0] ^= 1;
    eeprom.MACAddress[0] ^= 1;
    updateFactoryChecksum(&eeprom);
    CHECK(countUncommittedChanges() == 9);

    for (change = list.firstChangeEntry; change != NULL; change = change->nextChange) {
        memcpy(change->newSetting, change->origSettings, change->settingSize);
    }
    CHECK(countUncommittedChanges() == 3 && listSettingsChanges(NULL) == 0);
    CHECK(strcmp(xblastSettings.OSsettings.biosName512Bank, "Saved") == 0);
    clearSettingsChanges(&list);
}

static void testNoMemory(void) {
    OSSettingsChangeList list = {0};

    startTest("Unsaved settings: not enough memory");
    resetXbox(MODCHIP_ID_V1, false);
    xblastSettings.OSsettings.Quickboot ^= 1;
    xblastSettings.OSsettings.fanSpeed++;
    failingAllocation = 1;
    CHECK(listSettingsChanges(&list) == 2);
    CHECK(list.firstChangeEntry != NULL && list.firstChangeEntry->nextChange == NULL);
    clearSettingsChanges(&list);
}

static void testDamagedFiles(void) {
    static char          text[8192];
    OSSettingsChangeList list = {0};
    FATXPartition*       partition;
    FATXFILEINFO         saved;
    uint32_t             size;

    startTest("xblast.cfg: damaged files");
    resetXbox(MODCHIP_ID_V1, false);
    formatDisk();
    CHECK(saveSettingsFile() == 0);
    partition = FATXOpenDrive(0, 'C');
    CHECK(LoadFATXFile(partition, "XBlast\\xblast.cfg", &saved) && saved.fileSize < sizeof(text) / 2);
    CloseFATXPartition(partition);

    for (int i = 0; i < 1000; i++) {
        startRandom(i);
        memcpy(text, saved.buffer, saved.fileSize);
        size = damageText(text, saved.fileSize, sizeof(text));
        if (size == 0) { // Empty files can't be written
            continue;
        }
        writeCFGData(text, size);
        loadCFG();
        listSettingsChanges(&list);
        clearSettingsChanges(&list);
    }
    free(saved.buffer);
}

void testSettings(void) {
    testSettingList();
    testSaveAndLoad();
    testShownSettings();
    testLoadedFiles();
    testExampleFile();
    testLoadedValues();
    testIPAddresses();
    testLEDColors();
    testLoadedLines();
    testFanLimits();
    testTheme();
    testModchipSetting();
    testFanSpeedOfSMC();
    testLongNames();
    testChangeList();
    testNoMemory();
    testDamagedFiles();
}
