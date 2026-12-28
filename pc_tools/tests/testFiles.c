// SPDX-License-Identifier: GPL-2.0-or-later

#include "BootEEPROM.h"
#include "BootFATX.h"
#include "BootIde.h"
#include "EepromEditMenuActions.h"
#include "FlashMenuActions.h"
#include "MenuInits.h"
#include "ToolsMenuActions.h"
#include "XBlastScriptMenuActions.h"
#include "fakes.h"
#include "lpcmod_v1.h"
#include "string.h"
#include "tests.h"
#include "xblast/settings/xblastSettingsDefs.h"
#include <stdlib.h>

static uint8_t big[1024 * 1024];

static void    writeFile(char drive, char* folder, char* name, const void* data, uint32_t size) {
    FATXPartition* partition = FATXOpenDrive(0, drive);
    int            cluster   = FATXMakeDir(partition, FATX_ROOT_FAT_CLUSTER, "XBlast");

    cluster                  = FATXMakeDir(partition, cluster, folder);
    CHECK(FATXWriteFile(partition, cluster, name, data, size));
    CloseFATXPartition(partition);
}

static void testEepromFiles(void) {
    EEPROMDATA edited;

    startTest("EEPROM files: dump and restore");
    resetXbox(NO_MODCHIP, false);
    editeeprom = &edited;
    SELECT("E:", dumpEEPROM(NULL));
    CHECK(contains(screen, "No readable FATX partition"));

    formatDisk();
    eeprom.VideoFlags[2] ^= EEPROM_VidResolutionEnable480p; // The dump is what the chip holds
    SELECT("E:|Save in \\XBlast\\eeproms", dumpEEPROM(NULL));
    CHECK(contains(screen, "Success.") && contains(screen, "E:\\XBlast\\eeproms\\eeprom_1.bin"));
    SELECT("E:|Save in \\XBlast\\eeproms", dumpEEPROM(NULL));
    CHECK(contains(screen, "eeprom_2.bin"));

    memset(&edited, 0, sizeof(edited));
    SELECT("E:|[XBlast]|[eeproms]|eeprom_1.bin", restoreEEPROMFromFile(NULL));
    CHECK(memcmp(&edited, &origEeprom, sizeof(edited)) == 0);

    memset(big, 0x5C, 256);
    writeFile('C', "eeproms", "bad.bin", big, 256);
    writeFile('C', "eeproms", "long.bin", big, 257);
    SELECT("C:|[XBlast]|[eeproms]|bad.bin", restoreEEPROMFromFile(NULL));
    CHECK(contains(screen, "Invalid EEPROM"));
    CHECK(memcmp(&edited, &origEeprom, sizeof(edited)) == 0);
    CHECK(contains(menusShown, "long.bin") == false);

    xbox.diskFails = true;
    SELECT("E:", restoreEEPROMFromFile(NULL));
    CHECK(contains(screen, "No readable FATX partition"));
    editeeprom = NULL;
}

static void testDumpFolder(void) {
    startTest("EEPROM files: selecting where to save");
    resetXbox(NO_MODCHIP, false);
    formatDisk();
    writeFile('C', "mine", "other.bin", big, 256);

    breakOutOfMenu = 0;
    SELECT("C:|[XBlast]|[mine]|Save here", dumpEEPROM(NULL));
    CHECK(contains(screen, "Saved to \"C:\\XBlast\\mine\\eeprom_1.bin\" (256 bytes)") && breakOutOfMenu == 1);
    CHECK(strcmp(menusShown, "<Save to>C:;E:;<C:\\>Save in \\XBlast\\eeproms;Save here;[XBlast];<C:\\XBlast>Save here;[mine];<C:\\XBlast\\mine>Save here;") == 0);
    SELECT("C:|[XBlast]|[mine]|Save here", dumpEEPROM(NULL));
    CHECK(contains(screen, "\"C:\\XBlast\\mine\\eeprom_2.bin\""));
    SELECT("E:|Save here", dumpEEPROM(NULL));
    CHECK(contains(screen, "Saved to \"E:\\eeprom_1.bin\""));

    // What was saved can be selected. Only saving closes all the menus.
    breakOutOfMenu = 0;
    editeeprom     = malloc(sizeof(EEPROMDATA));
    SELECT("C:|[XBlast]|[mine]|eeprom_2.bin", restoreEEPROMFromFile(NULL));
    CHECK(memcmp(editeeprom, &origEeprom, sizeof(EEPROMDATA)) == 0 && breakOutOfMenu == 0);
    free(editeeprom);
    editeeprom      = NULL;

    // Another folder can be selected if it fails
    breakOutOfMenu  = 0;
    xbox.writesLeft = 0;
    SELECT("E:|Save here", dumpEEPROM(NULL));
    CHECK(contains(screen, "Unable to write to \"E:\\\"") && breakOutOfMenu == 0);
}

static void testBiosFiles(void) {
    startTest("BIOS files: only valid sizes can be flashed");
    resetXbox(NO_MODCHIP, false);
    formatDisk();
    writeFile('E', "bios", "256.bin", big, 256 * 1024);
    writeFile('E', "bios", "1024.bin", big, 1024 * 1024);
    writeFile('E', "bios", "other.bin", big, 256 * 1024 - 1);

    SELECT("E:|[XBlast]|[bios]|256.bin", flashFromHDD(NULL));
    CHECK(lastFlashedSize == 256 * 1024);
    CHECK(contains(menusShown, "1024.bin") && contains(menusShown, "other.bin") == false);
}

static void testRunScript(void) {
    static const char script[]  = "# comment\r\n  FOO( 1 , 2 )\r\n\r\nBAR(\"a b\") # end\n";
    static const char trimmed[] = "FOO(1,2)\n\nBAR(\"a b\")";

    startTest("Scripts: run from HDD");
    resetXbox(MODCHIP_ID_V1, false);
    formatDisk();
    writeFile('E', "scripts", "test.script", script, strlen(script));
    writeFile('E', "scripts", "empty.script", "# nothing\n\n", 11);
    memset(big, 'a', 65537);
    writeFile('E', "scripts", "big.script", big, 65537);

    SELECT("E:|[XBlast]|[scripts]|test.script", runScriptFromHDD(NULL));
    CHECK(lastScriptSize == sizeof(trimmed) && memcmp(lastScript, trimmed, sizeof(trimmed)) == 0);
    CHECK(contains(menusShown, "big.script") == false);

    lastScriptSize = 0;
    SELECT("E:|[XBlast]|[scripts]|empty.script", runScriptFromHDD(NULL));
    CHECK(lastScriptSize == 0 && contains(screen, "Nothing to run"));
}

static void saveScript(const char* text) {
    writeFile('C', "scripts", "boot.script", text, strlen(text));
    SELECT("C:|[XBlast]|[scripts]|boot.script", saveScriptToFlash(NULL));
}

static bool isSaved(const char* text) {
    return LPCmodSettings.flashScript.scriptSize == strlen(text) + 1 && strcmp((char*)LPCmodSettings.flashScript.scriptData, text) == 0;
}

static void testSaveScript(void) {
    const uint32_t maxSize = ScriptSavedInFlashMaxSizeInBytes;

    startTest("Scripts: save to flash");
    resetXbox(MODCHIP_ID_V1, false);
    formatDisk();
    saveScript("RUN(1)\n");
    CHECK(isSaved("RUN(1)"));
    saveScript("RUN(1)"); // No new line at the end
    CHECK(contains(screen, "already saved"));
    saveScript("RUN(0)\n"); // Same size
    CHECK(isSaved("RUN(0)"));
    saveScript("# nothing\n   ");
    CHECK(contains(screen, "Nothing to run") && isSaved("RUN(0)"));

    loadScriptFromFlash(NULL);
    CHECK(strcmp((char*)lastScript, "RUN(0)") == 0);

    // The new line at the end becomes a terminating character
    for (int i = 0; i <= maxSize; i++) {
        big[i] = (i % 50 == 49) ? '\n' : 'a'; // Longer lines get cut
    }
    big[maxSize] = '\n';
    writeFile('C', "scripts", "big.script", big, maxSize + 1);
    SELECT("C:|[XBlast]|[scripts]|big.script", saveScriptToFlash(NULL));
    CHECK(contains(screen, "too big") && isSaved("RUN(0)"));
    big[maxSize - 1] = '\n';
    writeFile('C', "scripts", "fits.script", big, maxSize);
    SELECT("C:|[XBlast]|[scripts]|fits.script", saveScriptToFlash(NULL));
    CHECK(LPCmodSettings.flashScript.scriptSize == maxSize);
}

static void testScriptMenu(void) {
    startTest("Scripts: only entries that can be used are shown");
    resetXbox(MODCHIP_ID_V1, false);
    formatDisk();
    XBlastScriptMenuDynamic(NULL);
    CHECK(strcmp(menusShown, "<Scripts>Run script from HDD/USB;Save script to flash;") == 0);

    // The menu follows what is in flash
    writeFile('C', "scripts", "bank.script", "RUN(1)\n", 7);
    breakOutOfMenu = 0;
    SELECT("Save script to flash|C:|[XBlast]|[scripts]|bank.script", XBlastScriptMenuDynamic(NULL));
    CHECK(breakOutOfMenu == 1 && isSaved("RUN(1)"));
    CHECK(contains(menusShown, "Save script to flash;Delete script from flash;Run script from flash;Enable Boot script : ;Enable Bank script : ;"));
    breakOutOfMenu = 0;
    SELECT("Save script to flash|C:|[XBlast]|[scripts]|bank.script", XBlastScriptMenuDynamic(NULL));
    CHECK(breakOutOfMenu == 0); // Same entries
    SELECT("Delete script from flash", XBlastScriptMenuDynamic(NULL));
    CHECK(breakOutOfMenu == 1 && contains(menusShown, "Save script to flash;Enable Bank script : ;"));
    breakOutOfMenu                    = 0;

    // bank.script is on the master HDD
    tsaHarddiskInfo[0].m_fDriveExists = 0;
    clearScreen();
    XBlastScriptMenuDynamic(NULL);
    CHECK(contains(menusShown, "Enable Bank script") == false);

    // What is enabled can always be disabled
    LPCmodSettings.OSsettings.runBootScript = 1;
    LPCmodSettings.OSsettings.runBankScript = 1;
    clearScreen();
    XBlastScriptMenuDynamic(NULL);
    CHECK(contains(menusShown, "Save script to flash;Enable Boot script : ;Enable Bank script : ;"));
}

void testFiles(void) {
    testEepromFiles();
    testDumpFolder();
    testBiosFiles();
    testRunScript();
    testSaveScript();
    testScriptMenu();
}
