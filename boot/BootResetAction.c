/*
 * Sequences the necessary post-reset actions from as soon as we are able to run C
 */

/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************
 */

#include "BootEEPROM.h"
#include "BootFATX.h"
#include "BootIde.h"
#include "BootInterrupts.h"
#include "BootLibrary.h"
#include "BootVideo.h"
#include "FlashDriver.h"
#include "FlashMenuActions.h"
#include "IconMenu.h"
#include "LED.h"
#include "LEDMenuActions.h"
#include "MenuActions.h"
#include "MenuInits.h"
#include "XBlastScriptMenuActions.h"
#include "boot.h"
#include "config.h"
#include "cpu.h"
#include "drivers/usb/sys/BootUSB.h"
#include "i2c.h"
#include "lib/cromwell/cromString.h"
#include "lib/time/timeManagement.h"
#include "lpcmod_v1.h"
#include "memory_layout.h"
#include "pci.h"
#include "string.h"
#include "video.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/menu/misc/ConfirmDialog.h"
#include "xblast/modchip/BootLCD.h"
#include "xblast/modchip/BootLPCMod.h"
#include "xblast/modchip/XeniumBanks.h"
#include "xblast/scriptEngine/xblastScriptEngine.h"
#include "xblast/settings/xblastSettings.h"
#include "xblast/settings/xblastSettingsChangeTracker.h"
#include "xblast/settings/xblastSettingsImportExport.h"
#include <stdlib.h>

JPEG                                jpegBackdrop;

int                                 nTempCursorMbrX, nTempCursorMbrY; // Where the text of the icon menu continues

extern volatile int                 nInteruptable;

volatile CURRENT_VIDEO_MODE_DETAILS vmode;

void                                ClearScreen(void) {
    BootVideoClearScreen(&jpegBackdrop, 0, 0xffff);
}

// For the icon menu. videosavepage must be allocated.
static void checkXeniumBanks(void) {
    memcpy(videosavepage, (void*)FB_START, FB_SIZE);
    VIDEO_ATTR = COLOR_WHITE;
    centerScreenPrintk(vmode.height - 180, "\2Checking banks...\2"); // Where the icon menu has its own text
    Flash_freeFlashFSM();                                            // Nothing is being flashed at this point, and the check is skipped if it looks like it
    XeniumBanks_scan();
    memcpy((void*)FB_START, videosavepage, FB_SIZE);
}

static void printMainMenuHeader(void) {
    ClearScreen();

    VIDEO_LEFT_MARGIN = 0;
    VIDEO_CURSOR_POSX = vmode.xmargin * 4;
    VIDEO_CURSOR_POSY = vmode.ymargin;
    printk("\n\n           \2" PROG_NAME " (%s) v" VERSION " Mod\n\n\2", isXBE() ? "XBE" : "ROM");

    VIDEO_CURSOR_POSX = vmode.xmargin * 4;
    VIDEO_CURSOR_POSY = vmode.ymargin + 64;
    VIDEO_ATTR        = COLOR_GREEN;
#ifdef DEV_FEATURES
    printk("           Modchip: %s    fHasHardware: 0x%04x   fSpecialEdition: %02x\n", getModchipName(), fHasHardware, fSpecialEdition);
    VIDEO_ATTR                    = COLOR_GRAY;
    const OBJECT_FLASH* bootFlash = NULL;
    Flash_ReadDeviceInfo(&bootFlash);
    printk("           THIS IS A WIP BUILD, flash manID= %x  devID= %x\n", bootFlash->flashType.m_bManufacturerId, bootFlash->flashType.m_bDeviceId);
#else
    printk("           Modchip: ");
    if (fSpecialEdition == MODCHIP_ID_V1_PRE_EDITION) {
        VIDEO_ATTR = COLOR_YELLOW;
    }
    printk("%s\n", getModchipName());
#endif

    VIDEO_ATTR = COLOR_GREEN;
    printk("           Xbox revision: %s ", getMotherboardRevisionString());
    VIDEO_ATTR = xbox_ram > 64 ? COLOR_GREEN : COLOR_ORANGE;
    printk("  CPU: %uMHz   RAM: %dMiB\n", getCPUSPeedInMHz(), xbox_ram);

    VIDEO_CURSOR_POSX = vmode.xmargin * 4;
    VIDEO_ATTR        = COLOR_WHITE;
}

// What the hardware registers contain. Most of them can't be read back.
static void initRegisterCopies(void) {
#ifdef SPITRACE
    // Required to populate GenPurposeIOs before toggling GPIOs.
    WriteToIO(XBLAST_CONTROL, FlashBank_OSBank); // switch to proper bank
    LPCMod_WriteIO(0x4, 0x4);                    // /CS to '1'
#endif

    debugSPIPrint(DEBUG_ALWAYS_SHOW, "XBlast OS is starting.\n");

    A19controlModBoot = BNKFULLTSOP;               // Start assuming no control over A19 line.
    xF70ELPCRegister  = 0x03;                      // Assume no control over the banks but we are booting from bank3
    x00FFLPCRegister  = ReadFromIO(XODUS_CONTROL); // Read A15 and D0 states.
                                                   // Should return 0x04 on normal boot, 0x08 on TSOP recovery.
    TSOPRecoveryMode  = 0;                         // We'll check later if TSOP flash is accessible.

#ifndef SPITRACE // LPCMod_WriteIO() has just set them
    GenPurposeIOs.GPO3     = 0;
    GenPurposeIOs.GPO2     = 0;
    GenPurposeIOs.GPO1     = 0;
    GenPurposeIOs.GPO0     = 0;
    GenPurposeIOs.GPI1     = 0;
    GenPurposeIOs.GPI0     = 0;
    GenPurposeIOs.A19BufEn = 0;
    GenPurposeIOs.EN_5V    = 0;
#endif
}

static void readImageHeader(void) {
    const uint32_t* header = (const uint32_t*)(CODE_LOC_START + 0x20);

    cromwell_config        = header[0];
    cromwell_retryload     = header[1];
    cromwell_2blversion    = header[2];
    cromwell_2blsize       = header[3];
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
        if (LPCmodSettings.OSsettings.fanSpeed < 10) {
            LPCmodSettings.OSsettings.fanSpeed = 10;
        } else if (LPCmodSettings.OSsettings.fanSpeed > 100) {
            LPCmodSettings.OSsettings.fanSpeed = 100;
        }

        I2CSetFanSpeed(LPCmodSettings.OSsettings.fanSpeed); // Else we're booting in ROM mode and have a fan speed to set.
    }
    debugSPIPrint(DEBUG_BOOT_LOG, "Fan speed adjustment if needed.\n");
}

// Sets it in what's saved too, so that it doesn't show as a change made by the user
static void setTSOPControl(uint8_t value) {
    LPCmodSettings.OSsettings.TSOPcontrol              = value;
    LPCmodSettingsOrigFromFlash.OSsettings.TSOPcontrol = value;
}

// Returns false if there were none, or if the user has reset them: it's the first boot then.
static bool loadSettingsFromFlash(void) {
    bool isLoaded;

    debugSPIPrint(DEBUG_BOOT_LOG, "Read persistent OS settings from flash.\n");
    isLoaded = bootReadXBlastOSSettings();
    if (isLoaded == false) {
        debugSPIPrint(DEBUG_BOOT_LOG, "No persistent OS settings found on flash. Created default settings.\n");
        LEDFirstBoot(NULL);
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
        LEDFirstBoot(NULL);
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

static void runBootScript(uint8_t* script, uint32_t size) {
    int bank = BNKOS;

    runScript(script, size, 1, &bank);
}

// Starts a bank without showing the menu. Returns if there's none to start.
static void quickbootIfEnabled(bool isEjectPressed) {
    if (LPCmodSettings.OSsettings.Quickboot == 0) {
        return;
    }
    debugSPIPrint(DEBUG_BOOT_LOG, "Check any Quickboot or EjectButton boot rule.\n");

    if (isEjectPressed) {
        if (LPCmodSettings.OSsettings.altBank != BNKOS) {
            debugSPIPrint(DEBUG_BOOT_LOG, "Eject button press boot detected.\n");
            debugSPIPrint(DEBUG_BOOT_LOG, "Going to alt Quickboot.\n");
            quickboot(LPCmodSettings.OSsettings.altBank);
        }
    } else if (traystate == ETS_NOTHING && LPCmodSettings.OSsettings.activeBank != BNKOS) { // Eject wasn't pressed since then
        debugSPIPrint(DEBUG_BOOT_LOG, "Going to Power Button Quickboot.\n");
        quickboot(LPCmodSettings.OSsettings.activeBank);
    }
}

// The boot script and quickboot. Not on the first boot, to be sure that the menu can be opened once.
static void runBootActions(bool isEjectPressed) {
    if (LPCmodSettings.OSsettings.runBootScript && isXBE() == false) {
        debugSPIPrint(DEBUG_BOOT_LOG, "Running boot script.\n");
        if (LPCmodSettings.flashScript.scriptSize > 0) {
            runBootScript(LPCmodSettings.flashScript.scriptData, LPCmodSettings.flashScript.scriptSize);
        }
        debugSPIPrint(DEBUG_BOOT_LOG, "Boot script execution done.\n");
    }

    if ((isXBlastOnLPC() || isXenium()) && isXBE() == false) { // Quickboot only if on the right hardware.
        quickbootIfEnabled(isEjectPressed);
        closeTray();
    }

    debugSPIPrint(DEBUG_BOOT_LOG, "No Quickboot or EjectButton boot this time.\n");
    initialSetLED(LPCmodSettings.OSsettings.LEDColor);
}

static void initMACAddress(void) {
    volatile uint8_t* registers = (uint8_t*)0xfef000a8; // Ethernet MMIO base + MAC register offset (<--thanks to Anders Gustafsson)

    for (int i = 0; i < 6; i++) {
        registers[i] = eeprom.MACAddress[5 - i]; // send it in backwards, its reversed by the driver
    }
}

static void loadImagesFromHDD(void) {
    // TODO: Load optional JPEG backdrop from HDD here. Maybe fetch skin name from cfg file?
    debugSPIPrint(DEBUG_BOOT_LOG, "Trying to load new JPEG from HDD.\n");
    if (LPCMod_ReadJPGFromHDD("\\XBlast\\icons.jpg") == 0) {
        debugSPIPrint(DEBUG_BOOT_LOG, "\"icons.jpg\" loaded. Moving on to \"backdrop.jpg\".\n");
    }
    if (LPCMod_ReadJPGFromHDD("\\XBlast\\backdrop.jpg") == 0) {
        debugSPIPrint(DEBUG_BOOT_LOG, "\"backdrop.jpg\" loaded. Repainting.\n");
        printMainMenuHeader();
    }
}

static bool isFolderFound(int cluster) {
    return cluster != -1 && cluster != 1;
}

static bool hasScript(FATXPartition* partition, int folderCluster, char* name) {
    FATXFILEINFO file;

    return FATXFindFile(partition, name, folderCluster, &file) && file.fileSize != 0;
}

// Turns off the scripts that aren't on the HDD
static void disableMissingScripts(void) {
    FATXPartition* partition = OpenFATXPartition(0, SECTOR_SYSTEM, SYSTEM_SIZE);
    int            folder;

    if (partition == NULL) {
        return;
    }

    folder = FATXFindDir(partition, FATX_ROOT_FAT_CLUSTER, "XBlast");
    if (isFolderFound(folder)) {
        folder = FATXFindDir(partition, folder, "scripts");
    }
    if (isFolderFound(folder)) {
        if (hasScript(partition, folder, "bank.script") == false) {
            LPCmodSettings.OSsettings.runBankScript = 0;
        }
        if (hasScript(partition, folder, "boot.script") == false) {
            LPCmodSettings.OSsettings.runBootScript = 0;
        }
    }
    CloseFATXPartition(partition);
}

// For the hardware that can't keep them in flash
static void loadSettingsFromHDD(void) {
    _LPCmodSettings settings;
    FATXFILEINFO    script;

    debugSPIPrint(DEBUG_BOOT_LOG, "Trying to load settings from cfg file on HDD.\n");
    if (LPCMod_ReadCFGFromHDD(&settings) != 0) {
        return;
    }
    importNewSettingsFromCFGLoad(&settings);
    disableMissingScripts();
    // That's what is saved. Only what the user changes from now on is uncommitted.
    memcpy(&LPCmodSettingsOrigFromFlash, &LPCmodSettings, sizeof(LPCmodSettings));

    // One in flash is used instead
    if (LPCmodSettings.OSsettings.runBootScript && LPCmodSettings.flashScript.scriptSize == 0) {
        debugSPIPrint(DEBUG_BOOT_LOG, "Running boot script.\n");
        if (loadScriptFromHDD("\\XBlast\\scripts\\boot.script", &script)) {
            runBootScript(script.buffer, script.fileSize);
            free(script.buffer);
        }
        debugSPIPrint(DEBUG_BOOT_LOG, "Boot script execution done.\n");
    }
}

static bool isNewDrive(const tsHarddiskInfo* drive) {
    const bool isLocked = drive->m_securitySettings & 0x0002;

    return drive->m_fDriveExists && drive->m_fAtapi == false && drive->m_dwCountSectorsTotal >= (SECTOR_EXTEND - 1) &&
           isLocked == false && drive->m_enumDriveType != EDT_XBOXFS;
}

// Asks first
static void formatNewDrive(int driveId) {
    char question[50];

    debugSPIPrint(DEBUG_BOOT_LOG, "No FATX detected on %s HDD.\n", driveId ? "Slave" : "Master");
    // We save the complete framebuffer to memory (we restore at exit)
    memcpy(videosavepage, (void*)FB_START, FB_SIZE);
    sprintf(question, "Format new drive (%s)?", driveId ? "slave" : "master");
    if (ConfirmDialog(question)) {
        debugSPIPrint(DEBUG_BOOT_LOG, "Formatting base partitions.\n");
        FATXFormatDriveC(driveId, 0); //'0' is for non verbose
        FATXFormatDriveE(driveId, 0);
        FATXFormatCacheDrives(driveId, 0);
        FATXSetBRFR(driveId);
        // If there's enough sectors to make F and/or G drive(s).
        if (tsaHarddiskInfo[driveId].m_dwCountSectorsTotal >= (SECTOR_EXTEND + SECTORS_SYSTEM)) {
            debugSPIPrint(DEBUG_BOOT_LOG, "Show user extended partitions format options.\n");
            DrawLargeHDDTextMenu(driveId); // Launch LargeHDDMenuInit textmenu.
        }

        if (tsaHarddiskInfo[driveId].m_fHasPartitionTable == 0) {
            FATXSetInitMBR(driveId); // Since I'm such a nice program, I will write the partition table
        }
        debugSPIPrint(DEBUG_BOOT_LOG, "HDD format done.\n");
    }
    memcpy((void*)FB_START, videosavepage, FB_SIZE);
}

static void showIconMenu(void) {
    IconMenuInit();
    debugSPIPrint(DEBUG_BOOT_LOG, "Starting IconMenu.\n");
    while (IconMenu()) {
        ClearScreen();
        printMainMenuHeader();
    }
    // Good practice.
    IconMenuFree();
    free(videosavepage);
}

// Never returns. Restarting XBlast OS from the menu also calls this, nothing can be expected to be 0.
void BootResetAction(void) {
    bool isEjectPressed, isFirstBoot;

    initRegisterCopies();
    readImageHeader();

    VIDEO_CURSOR_POSX = 40;
    VIDEO_CURSOR_POSY = 140;
    VIDEO_AV_MODE     = 0xff;
    VIDEO_ATTR        = COLOR_WHITE;
    nInteruptable     = 0;

    // init malloc() and free() structures
    MemoryManagementInitialization((void*)MEMORYMANAGERSTART, MEMORYMANAGERSIZE);
    debugSPIPrint(DEBUG_BOOT_LOG, "Init soft MMU.\n");

    BootInterruptsWriteIdt();
    BootPciPeripheralInitialization();

    smcWrite(SMC_REG_RESET_ON_EJECT, SMC_RESET_ON_EJECT_DISABLED);
    isEjectPressed = smcRead(SMC_REG_TRAY_STATE) & 0x01;
    if (isEjectPressed) {
        closeTray();
    }

    /* Here, the interrupts are Switched on now */
    BootPciInterruptEnable();
    /* We allow interrupts */
    nInteruptable = 1;

    BootStartUSB();
    debugSPIPrint(DEBUG_BOOT_LOG, "USB init done.\n");

    Flash_Init();
    identifyModchipHardware();

    // Reset the AGP bus and start with good condition
    BootAGPBUSInitialization();

    smcRead(SMC_REG_INTERRUPT_REASON);     // dummy Query IRQ
    smcWrite(SMC_REG_INTERRUPT_ENABLE, 1); // Enable PIC interrupts. Cannot be deactivated once set.

    if (isEjectPressed == false && isXBE() == false) {
        setLED("rrrr"); // Signal the user to press Eject button to avoid Quickboot.
    }
    wait_us_blocking(760000);

    isFirstBoot = loadSettingsFromFlash() == false;

    cache_disable();
    display_cpuid_update_microcode();
    cache_enable();

    identifyXboxHardware();
    initEEPROM();
    smcWrite(SMC_REG_SCRATCH, SMC_SCRATCH_SKIP_ANIMATION);

    settingsTrackerInit();
    setCFGFileTransferPtr(&LPCmodSettings, &settingsPtrStruct);

    memset((void*)FB_START, 0x00, FB_SIZE);
    BootVgaInitializationKernelNG((CURRENT_VIDEO_MODE_DETAILS*)&vmode);
    jpegBackdrop.pData     = NULL;
    jpegBackdrop.pBackdrop = NULL; // Static memory alloc now.

    if (isTSOPSplitCapable() == false) {
        // Make sure to not show split TSOP options. Useful if modchip was moved from 1 console to another.
        setTSOPControl(0);
    }

    if (isFirstBoot) {
        debugSPIPrint(DEBUG_BOOT_LOG, "First boot so no script or bank loading before going to OS at least once.\n");
    } else {
        runBootActions(isEjectPressed);
    }

    if (BootVideoInitJPEGBackdropBuffer(&jpegBackdrop)) { // malloc backdrop bitmap
        BootVideoLoadDefaultIcons(&jpegBackdrop);
    }
    // paint the backdrop
    debugSPIPrint(DEBUG_BOOT_LOG, "Print Main Menu header.\n");
    printMainMenuHeader();

    initMACAddress();

    debugSPIPrint(DEBUG_BOOT_LOG, "Starting IDE init.\n");
    BootIdeInit();
    debugSPIPrint(DEBUG_BOOT_LOG, "IDE init done.\n");

    // Load images and settings from the HDD. But first do we have a HDD on Master?
    if (tsaHarddiskInfo[0].m_fDriveExists && tsaHarddiskInfo[0].m_fAtapi == false) {
        debugSPIPrint(DEBUG_BOOT_LOG, "Master HDD exist.\n");
        if (isFirstBoot == false) {
            loadImagesFromHDD();
        }
        if (areSettingsInFlash() == false) { // Also on the first boot
            loadSettingsFromHDD();
        }
    }

    VIDEO_CURSOR_POSX = vmode.xmargin;
    VIDEO_CURSOR_POSY = vmode.ymargin;
    printk("\n\n\n\n");
    nTempCursorMbrX = VIDEO_CURSOR_POSX;
    nTempCursorMbrY = VIDEO_CURSOR_POSY;

    videosavepage   = malloc(FB_SIZE);

    for (int i = 0; i < 2; i++) {
        if (isNewDrive(&tsaHarddiskInfo[i])) {
            formatNewDrive(i);
        }
    }

    if (isXenium()) {
        checkXeniumBanks();
    }

    showIconMenu();

    // Should never come back here.
    while (1)
        ;
}
