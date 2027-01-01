// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * Sequences the necessary post-reset actions from as soon as we are able to run C
 */

#include "BootEEPROM.h"
#include "BootFATX.h"
#include "BootIde.h"
#include "BootInterrupts.h"
#include "BootVideo.h"
#include "FlashDriver.h"
#include "Heap.h"
#include "IconMenu.h"
#include "LED.h"
#include "LEDMenuActions.h"
#include "MenuActions.h"
#include "MenuInits.h"
#include "ModchipRegisters.h"
#include "PciSetup.h"
#include "SerialPort.h"
#include "XBlastScriptMenuActions.h"
#include "boot.h"
#include "config.h"
#include "cpu.h"
#include "drivers/ethernet/forcedethRegisters.h"
#include "drivers/usb/sys/BootUSB.h"
#include "drivers/video/ScreenSaver.h"
#include "i2c.h"
#include "lib/misc/print.h"
#include "lib/time/timeManagement.h"
#include "memory_layout.h"
#include "string.h"
#include "video.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/menu/misc/ConfirmDialog.h"
#include "xblast/modchip/BootLCD.h"
#include "xblast/modchip/ModchipBanks.h"
#include "xblast/modchip/ModchipControl.h"
#include "xblast/modchip/UserBanks.h"
#include "xblast/scriptEngine/xblastScriptEngine.h"
#include "xblast/settings/xblastSettings.h"
#include "xblast/settings/xblastSettingsChangeTracker.h"
#include "xblast/settings/xblastSettingsImportExport.h"
#include <stdlib.h>

volatile VideoMode vmode;

// For the icon menu
static void        checkUserBanks(void) {
    saveScreen();
    textColor = getTheme()->text;
    centerScreenPrintk(ICON_MENU_TOP, "\2Checking banks...\2"); // Where the icon menu has its own text
    Flash_finish();                                             // Nothing is being flashed at this point, and the check is skipped if it looks like it
    UserBanks_scan();
    restoreScreen();
}

void printMainMenuHeader(void) {
    const UserBank* bank = getStartUserBank();
    char            modchip[60], first[100], second[100];

    strcpy(modchip, getModchipName());
    if (bank != NULL) {
        sprintf(&modchip[strlen(modchip)], " (%s)", bank->name);
    }

    BootVideoClearScreen(0, 0xffff);

    textLeftMargin = MAIN_MENU_MARGIN;
    textColor      = getTheme()->text;
    centerScreenPrintk(vmode.ymargin + 32, "\2" PROG_NAME " (%s) Zee's Mod", isXBE() ? "XBE" : "ROM");

    textY = vmode.ymargin + 64;
#ifdef DEV_FEATURES
    sprintf(first, "Modchip: %s    ID: 0x%04x   Pre-Edition: %s", modchip, getModchipId(), isPreEdition() ? "yes" : "no");
    centerScreenPrintTwoColors(first, getTheme()->good, "", getTheme()->good);
    Flash_ReadDeviceInfo();
    sprintf(first, "Developer build, flash manID= %x  devID= %x", flashDevice.type.manufacturerId, flashDevice.type.deviceId);
    centerScreenPrintTwoColors(first, getTheme()->dimText, "", getTheme()->dimText);
#else
    centerScreenPrintTwoColors("Modchip: ", getTheme()->good, modchip, isPreEdition() ? getTheme()->selected : getTheme()->good);
#endif

    sprintf(first, "Xbox revision: %s ", getMotherboardRevisionString());
    sprintf(second, "  CPU: %uMHz   RAM: %dMiB", getCPUSPeedInMHz(), xbox_ram);
    centerScreenPrintTwoColors(first, getTheme()->good, second, xbox_ram > 64 ? getTheme()->good : getTheme()->warning);

    textX     = vmode.xmargin + textLeftMargin;
    textColor = getTheme()->text;
}

// What the hardware registers contain. Most of them can't be read back.
static void initRegisterCopies(void) {
#ifdef SPITRACE
    // Required to populate GenPurposeIOs before toggling GPIOs.
    WriteToIO(XBLAST_CONTROL, FlashBank_OSBank);         // switch to proper bank
    changeModchipPins(SPI_CHIP_SELECT, SPI_CHIP_SELECT); // Nothing is selected
#endif

    debugSPIPrint(DEBUG_ALWAYS_SHOW, "XBlast OS is starting.\n");

    A19controlModBoot = BNKFULLTSOP;               // Start assuming no control over A19 line.
    x00FFLPCRegister  = ReadFromIO(XODUS_CONTROL); // Read A15 and D0 states.
                                                   // Should return 0x04 on normal boot, 0x08 on TSOP recovery.
    TSOPRecoveryMode  = 0;                         // We'll check later if TSOP flash is accessible.

#ifndef SPITRACE // changeModchipPins() has just set them
    memset(&GenPurposeIOs, 0, sizeof(GenPurposeIOs));
#endif
}

static void readImageHeader(void) {
    start_mode = *(const uint32_t*)(CODE_LOC_START + 0x20); // See BootStartup.S
}

static void closeTray(void) {
    smcRead(SMC_REG_INTERRUPT_REASON); // dummy Query IRQ
    smcWrite(SMC_REG_TRAY_STATE, 0);   // Clear Tray Register
    smcWrite(SMC_REG_TRAY, SMC_TRAY_CLOSE);
}

static void initFanSpeed(void) {
    if (isXBE() && isXBlastOnLPC() == false) // If coming from XBE and no XBlast Mod is detected
    {
        followSMCFanSpeed(); // Get previously set fan speed
    } else {
        // Make sure fan speed is always within normal values.
        xblastSettings.OSsettings.fanSpeed = limitFanSpeed(xblastSettings.OSsettings.fanSpeed);
        smcSetFanSpeed(xblastSettings.OSsettings.fanSpeed); // Else we're booting in ROM mode and have a fan speed to set.
    }
    debugSPIPrint(DEBUG_BOOT_LOG, "Fan speed adjustment if needed.\n");
}

// Sets it in what's saved too, so that it doesn't show as a change made by the user
static void setTSOPControl(uint8_t value) {
    xblastSettings.OSsettings.TSOPcontrol = value;
    savedSettings.OSsettings.TSOPcontrol  = value;
}

// Returns false if there were none, or if the user has reset them: it's the first boot then.
static bool loadSettingsFromFlash(void) {
    bool isLoaded;

    debugSPIPrint(DEBUG_BOOT_LOG, "Read persistent OS settings from flash.\n");
    isLoaded = bootReadXBlastOSSettings();
    useModchipChoice(xblastSettings.OSsettings.modchip); // With the XBE, they can be in another bank than the one we started from
    if (isLoaded == false) {
        debugSPIPrint(DEBUG_BOOT_LOG, "No persistent OS settings found on flash. Created default settings.\n");
        LEDOrange(NULL);
    }

    initFanSpeed();

    if (isPureXBlast() && isXBlastOnTSOP()) {
        setTSOPControl(GenPurposeIOs.A19BufEn);
        debugSPIPrint(DEBUG_BOOT_LOG, "Buffer enable for A19 control : %sabled.\n", GenPurposeIOs.A19BufEn ? "En" : "Dis");
    }

    BootLCDInit(); // Basic init. Do it even if no LCD is connected on the system.
    debugSPIPrint(DEBUG_BOOT_LOG, "BootLCDInit done.\n");

    if (isLoaded == false) {
        return false;
    }

    if (emergencyRecoverSettings()) {
        debugSPIPrint(DEBUG_BOOT_LOG, "Emergency recover triggered. Resetting settings.\n");
        isLoaded = false;
        LEDOrange(NULL);
    }
    if (isLCDSupported()) {
        debugSPIPrint(DEBUG_BOOT_LOG, "Check if we need to drive the LCD.\n");
        assertInitLCD(); // Function in charge of checking if a init of LCD is needed.
    }
    return isLoaded;
}

static void initEEPROM(void) {
    eepromChangeTrackerInit();
    BootEepromReadEntireEEPROM();
    memcpy(&origEeprom, &eeprom, sizeof(EEPROMDATA));
    debugSPIPrint(DEBUG_BOOT_LOG, "Initial EEprom read.\n");
}

static void runBootScript(const uint8_t* script, uint32_t size) {
    int bank = BNKOS;

    runScript(script, size, 1, &bank);
}

// Starts a bank without showing the menu. Returns if there's none to start.
static void quickbootIfEnabled(bool isEjectPressed) {
    if (xblastSettings.OSsettings.Quickboot == 0) {
        return;
    }
    debugSPIPrint(DEBUG_BOOT_LOG, "Check any Quickboot or EjectButton boot rule.\n");

    if (isEjectPressed) {
        if (xblastSettings.OSsettings.altBank != BNKOS) {
            debugSPIPrint(DEBUG_BOOT_LOG, "Eject button press boot detected.\n");
            debugSPIPrint(DEBUG_BOOT_LOG, "Going to alt Quickboot.\n");
            quickboot(xblastSettings.OSsettings.altBank);
        }
    } else if (trayState == TRAY_NO_EVENT && xblastSettings.OSsettings.activeBank != BNKOS) { // Eject wasn't pressed since then
        debugSPIPrint(DEBUG_BOOT_LOG, "Going to Power Button Quickboot.\n");
        quickboot(xblastSettings.OSsettings.activeBank);
    }
}

// The boot script and quickboot. Not on the first boot, to be sure that the menu can be opened once.
static void runBootActions(bool isEjectPressed) {
    if (xblastSettings.OSsettings.runBootScript && isXBE() == false) {
        debugSPIPrint(DEBUG_BOOT_LOG, "Running boot script.\n");
        if (xblastSettings.flashScript.scriptSize > 0) {
            runBootScript(xblastSettings.flashScript.scriptData, xblastSettings.flashScript.scriptSize);
        }
        debugSPIPrint(DEBUG_BOOT_LOG, "Boot script execution done.\n");
    }

    if (hasModchipBanks() && isXBE() == false) { // Quickboot only if on the right hardware.
        quickbootIfEnabled(isEjectPressed);
        closeTray();
    }

    debugSPIPrint(DEBUG_BOOT_LOG, "No Quickboot or EjectButton boot this time.\n");
    initialSetLED(xblastSettings.OSsettings.LEDColor);
}

static void initMACAddress(void) {
    volatile uint8_t* registers = (uint8_t*)(NIC_BASE + NvRegMacAddrA); // Thanks to Anders Gustafsson

    for (int i = 0; i < 6; i++) {
        registers[i] = eeprom.MACAddress[5 - i]; // send it in backwards, its reversed by the driver
    }
}

static bool findFolder(FATXPartition* partition, int parentCluster, const char* name, DirEntry* folder) {
    return FATXFind(partition, parentCluster, name, folder) == 1 && folder->isDirectory;
}

static bool hasScript(FATXPartition* partition, const DirEntry* folder, const char* name) {
    DirEntry file;

    return FATXFind(partition, folder->start, name, &file) == 1 && file.isDirectory == false && file.size != 0;
}

// Turns off the scripts that aren't on the HDD
static void disableMissingScripts(void) {
    FATXPartition* partition = OpenFATXPartition(0, SECTOR_SYSTEM, SYSTEM_SIZE);
    DirEntry       folder, scripts;

    if (partition == NULL) {
        return;
    }

    if (findFolder(partition, FATX_ROOT_FAT_CLUSTER, "XBlast", &folder) && findFolder(partition, folder.start, "scripts", &scripts)) {
        if (hasScript(partition, &scripts, "bank.script") == false) {
            xblastSettings.OSsettings.runBankScript = 0;
        }
        if (hasScript(partition, &scripts, "boot.script") == false) {
            xblastSettings.OSsettings.runBootScript = 0;
        }
    }
    CloseFATXPartition(partition);
}

// For the hardware that can't keep them in flash
static void loadSettingsFromHDD(void) {
    XBlastSettings settings;
    FATXFILEINFO   script;

    debugSPIPrint(DEBUG_BOOT_LOG, "Trying to load settings from cfg file on HDD.\n");
    if (readSettingsFile(&settings) != CFGResult_OK) {
        return;
    }
    if (useModchipChoice(settings.OSsettings.modchip)) {
        debugSPIPrint(DEBUG_BOOT_LOG, "Modchip of the cfg file: %s\n", getModchipName());
    }
    importNewSettingsFromCFGLoad(&settings);
    printMainMenuHeader(); // With the theme of the file
    disableMissingScripts();
    // That's what is saved. Only what the user changes from now on is uncommitted.
    memcpy(&savedSettings, &xblastSettings, sizeof(xblastSettings));

    // One in flash is used instead
    if (xblastSettings.OSsettings.runBootScript && xblastSettings.flashScript.scriptSize == 0) {
        debugSPIPrint(DEBUG_BOOT_LOG, "Running boot script.\n");
        if (loadScriptFromHDD("\\XBlast\\scripts\\boot.script", &script)) {
            runBootScript(script.buffer, script.fileSize);
            free(script.buffer);
        }
        debugSPIPrint(DEBUG_BOOT_LOG, "Boot script execution done.\n");
    }
}

static bool isNewDrive(const int driveId) {
    return isHardDrive(driveId) && driveInfo[driveId].sectorCount >= (SECTOR_EXTEND - 1) &&
           hasDrivePassword(driveId) == false && driveInfo[driveId].isFATX == false;
}

// Asks first
static void formatNewDrive(int driveId) {
    char question[50];

    debugSPIPrint(DEBUG_BOOT_LOG, "No FATX detected on %s HDD.\n", driveId ? "Slave" : "Master");
    saveScreen();
    sprintf(question, "Format new drive (%s)?", driveId ? "slave" : "master");
    if (ConfirmDialog(question)) {
        debugSPIPrint(DEBUG_BOOT_LOG, "Formatting base partitions.\n");
        FATXFormatDriveC(driveId, false);
        FATXFormatDriveE(driveId, false);
        FATXFormatCacheDrives(driveId, false);
        FATXSetBRFR(driveId);
        // If there's enough sectors to make F and/or G drive(s).
        if (driveInfo[driveId].sectorCount >= (SECTOR_EXTEND + SECTORS_SYSTEM)) {
            debugSPIPrint(DEBUG_BOOT_LOG, "Show user extended partitions format options.\n");
            DrawLargeHDDTextMenu(driveId); // Launch LargeHDDMenuInit textmenu.
        }

        if (driveInfo[driveId].hasPartitionTable == false) {
            FATXSetInitMBR(driveId); // Since I'm such a nice program, I will write the partition table
        }
        debugSPIPrint(DEBUG_BOOT_LOG, "HDD format done.\n");
    }
    restoreScreen();
}

// Until there's a screen
static void initTextPosition(void) {
    textX     = 10;
    textY     = 140;
    avPack    = 0xff;
    textColor = getTheme()->text;
}

// Returns true if the console was turned on with the eject button
static bool wasEjectPressed(void) {
    bool isPressed;

    smcWrite(SMC_REG_RESET_ON_EJECT, SMC_RESET_ON_EJECT_DISABLED);
    isPressed = smcRead(SMC_REG_TRAY_STATE) & 0x01;
    if (isPressed) {
        closeTray();
    }
    return isPressed;
}

static void initDevices(void) {
    BootStartUSB();
    debugSPIPrint(DEBUG_BOOT_LOG, "USB init done.\n");

    Flash_Init();
    identifyModchipHardware();

    // Reset the AGP bus and start with good condition
    BootAGPBUSInitialization();

    smcRead(SMC_REG_INTERRUPT_REASON);     // dummy Query IRQ
    smcWrite(SMC_REG_INTERRUPT_ENABLE, 1); // Enable PIC interrupts. Cannot be deactivated once set.
}

static void updateMicrocode(void) {
    cache_disable();
    loadMicrocodeUpdate();
    cache_enable();
}

static void initScreen(void) {
    memset((void*)FB_START, 0x00, FB_SIZE);
    initVideo();
    keepScreenOn(); // The time starts again at 0 when XBlast OS is restarted
}

static void initDrives(void) {
    debugSPIPrint(DEBUG_BOOT_LOG, "Starting IDE init.\n");
    BootIdeInit();
    debugSPIPrint(DEBUG_BOOT_LOG, "IDE init done.\n");

    // Load settings from the HDD. But first do we have a HDD on Master?
    if (isHardDrive(0)) {
        debugSPIPrint(DEBUG_BOOT_LOG, "Master HDD exist.\n");
        if (areSettingsInFlash() == false) { // Also on the first boot
            loadSettingsFromHDD();
        }
    }
}

// Never returns. Restarting XBlast OS from the menu also calls this, nothing can be expected to be 0.
void BootResetAction(void) {
    bool isEjectPressed, isFirstBoot;

    initSerialPort(); // First, for the debug messages
    initRegisterCopies();
    readImageHeader();
    initTextPosition();
    isHardwareReady = false;

    initHeap();
    BootInterruptsWriteIdt();
    BootPciPeripheralInitialization();
    isEjectPressed = wasEjectPressed();
    enableInterrupts();
    isHardwareReady = true;

    initDevices();
    if (isEjectPressed == false && isXBE() == false) {
        setLED("rrrr"); // Signal the user to press Eject button to avoid Quickboot.
    }
    wait_us_blocking(760000);
    isFirstBoot = loadSettingsFromFlash() == false;

    updateMicrocode();
    identifyXboxHardware();
    initEEPROM();
    smcWrite(SMC_REG_SCRATCH, SMC_SCRATCH_SKIP_ANIMATION);
    settingsTrackerInit();
    initScreen();

    if (isTSOPSplitCapable() == false) {
        // Make sure to not show split TSOP options. Useful if modchip was moved from 1 console to another.
        setTSOPControl(0);
    }
    if (isFirstBoot) {
        debugSPIPrint(DEBUG_BOOT_LOG, "First boot so no script or bank loading before going to OS at least once.\n");
    } else {
        runBootActions(isEjectPressed);
    }

    debugSPIPrint(DEBUG_BOOT_LOG, "Print Main Menu header.\n");
    printMainMenuHeader();
    initMACAddress();
    initDrives();

    initSavedScreen();
    for (int i = 0; i < 2; i++) {
        if (isNewDrive(i)) {
            formatNewDrive(i);
        }
    }
    if (hasUserBanks()) {
        checkUserBanks();
    }

    IconMenuInit();
    debugSPIPrint(DEBUG_BOOT_LOG, "Starting IconMenu.\n");
    IconMenu();
}
