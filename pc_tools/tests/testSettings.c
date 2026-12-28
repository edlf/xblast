#include "BootFATX.h"
#include "MenuInits.h"
#include "SystemMenuActions.h"
#include "boot.h"
#include "fakes.h"
#include "lpcmod_v1.h"
#include "string.h"
#include "tests.h"
#include "xblast/settings/xblastSettings.h"
#include "xblast/settings/xblastSettingsChangeTracker.h"
#include "xblast/settings/xblastSettingsDefs.h"
#include "xblast/settings/xblastSettingsImportExport.h"

static unsigned int countChanges(void) {
    return LPCMod_CountNumberOfChangesInSettings(false, NULL);
}

static void writeCFG(const char *text) {
    FATXPartition *partition = FATXOpenDrive(0, 'C');
    const int      folder    = FATXMakeDir(partition, FATX_ROOT_FAT_CLUSTER, "XBlast");

    CHECK(FATXWriteFile(partition, folder, "xblast.cfg", (const unsigned char *)text, strlen(text)));
    CloseFATXPartition(partition);
}

// Like at startup
static bool loadCFG(void) {
    _LPCmodSettings    loaded;
    _settingsPtrStruct pointers;

    setCFGFileTransferPtr(&loaded, &pointers);
    if (LPCMod_ReadCFGFromHDD(&loaded, &pointers) != 0) {
        return false;
    }
    importNewSettingsFromCFGLoad(&loaded);
    return true;
}

static void testSaveAndLoad(void) {
    _LPCmodSettings saved;

    startTest("xblast.cfg: what is saved can be loaded");
    resetXbox(SYSCON_ID_V1, false);
    formatDisk();
    LPCmodSettings.OSsettings.Quickboot     = 1;
    LPCmodSettings.OSsettings.fanSpeed      = 46;
    LPCmodSettings.OSsettings.bootTimeout   = 30;
    LPCmodSettings.OSsettings.activeBank    = BNK256;
    LPCmodSettings.OSsettings.staticIP[3]   = 77;
    LPCmodSettings.OSsettings.staticDNS2[0] = 8;
    LPCmodSettings.LCDsettings.lcdType      = LCDTYPE_KS0073;
    strcpy(LPCmodSettings.OSsettings.biosName512Bank, "My BIOS");
    strcpy(LPCmodSettings.LCDsettings.customString3, "12345678901234567890");
    memcpy(&saved, &LPCmodSettings, sizeof(saved));
    CHECK(LPCMod_SaveCFGToHDD() == 0);

    memcpy(&LPCmodSettings, &LPCmodSettingsOrigFromFlash, sizeof(LPCmodSettings));
    CHECK(loadCFG());
    CHECK(memcmp(&saved, &LPCmodSettings, sizeof(saved)) == 0);
    CHECK(xbox.fanSpeed == 46);
}

static void testLoadedFiles(void) {
    char line[400];

    startTest("xblast.cfg: files made by hand");
    resetXbox(SYSCON_ID_V1, false);
    CHECK(loadCFG() == false); // Not formatted
    formatDisk();
    CHECK(loadCFG() == false); // No file

    writeCFG("# comment\r\n\r\nfanspeed=60\r\nstaticip=10.0.0.9\r\nquickboot=yes");
    CHECK(loadCFG());
    CHECK(LPCmodSettings.OSsettings.fanSpeed == 60);
    CHECK(LPCmodSettings.OSsettings.staticIP[0] == 10 && LPCmodSettings.OSsettings.staticIP[3] == 9);
    CHECK(LPCmodSettings.OSsettings.Quickboot == 1);
    CHECK(countChanges() == 3); // Anything else kept its value

    memset(line, 'x', sizeof(line) - 1);
    line[sizeof(line) - 1] = '\0';
    strcpy(&line[350], "\nfanspeed=70\n");
    writeCFG(line);
    CHECK(loadCFG());
    CHECK(LPCmodSettings.OSsettings.fanSpeed == 70);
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

static void testFanSpeedOfSMC(void) {
    startTest("Fan speed: only a change made by the user is one");
    resetXbox(NO_MODCHIP, true);
    xbox.fanSpeed = 36;
    followSMCFanSpeed();
    CHECK(LPCmodSettings.OSsettings.fanSpeed == 36 && countChanges() == 0);

    LPCmodSettings.OSsettings.fanSpeed = 50;
    followSMCFanSpeed();
    CHECK(LPCmodSettings.OSsettings.fanSpeed == 50 && countChanges() == 1);

    // The saved speed is used with a modchip
    resetXbox(SYSCON_ID_V1, true);
    xbox.fanSpeed = 36;
    followSMCFanSpeed();
    CHECK(LPCmodSettings.OSsettings.fanSpeed == LPCmodSettingsOrigFromFlash.OSsettings.fanSpeed);
}

static void testLongNames(void) {
    OSSettingsChangeList list = {0};

    startTest("Settings: changes with long names");
    resetXbox(SYSCON_ID_V1, false);
    strcpy(LPCmodSettingsOrigFromFlash.OSsettings.biosName512Bank, "12345678901234567890");
    strcpy(LPCmodSettings.OSsettings.biosName512Bank, "ABCDEFGHIJKLMNOPQRST");
    CHECK(LPCMod_CountNumberOfChangesInSettings(true, &list) == 1);
    CHECK(strcmp(list.firstChangeEntry->changeString, "\"12345678901234567890\" -> \"ABCDEFGHIJKLMNOPQRST\"") == 0);
    cleanOSSettingsChangeListStruct(&list);
}

void testSettings(void) {
    testSaveAndLoad();
    testLoadedFiles();
    testFanLimits();
    testFanSpeedOfSMC();
    testLongNames();
}
