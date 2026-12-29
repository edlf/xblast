// SPDX-License-Identifier: GPL-2.0-or-later

#include "ResetMenuActions.h"
#include "BootEEPROM.h"
#include "FlashUi.h"
#include "WebServerOps.h"
#include "boot.h"
#include "drivers/usb/sys/BootUSB.h"
#include "i2c.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/PowerManagement.h"
#include "xblast/modchip/BootLPCMod.h"

void SlowReboot(void* ignored) {
    if (SaveXBlastOSSettings()) {
        assertWriteEEPROM();
        BootStopUSB();
        showStoppingDrive("Power cycle");
        I2CRebootSlow();
    }
}

void QuickReboot(void* ignored) {
    if (SaveXBlastOSSettings()) {
        assertWriteEEPROM();
        BootStopUSB();
        I2CRebootQuick();
    }
}

void PowerOff(void* ignored) {
    if (SaveXBlastOSSettings()) {
        assertWriteEEPROM();
        showStoppingDrive("Power off");
        I2CPowerOff();
    }
}

void SlowRebootNoSave(void* ignored) {
    BootStopUSB();
    showStoppingDrive("Power cycle");
    I2CRebootSlow();
}

void QuickRebootNoSave(void* ignored) {
    BootStopUSB();
    I2CRebootQuick();
}

// Only makes sense when started from the XBE. The kernel is gone by now, so reboot into the BIOS we came from.
void ReturnToDashboard(void* ignored) {
    if (canPowerDown() && SaveXBlastOSSettings()) {
        assertWriteEEPROM();
        BootStopUSB();

        if (isXBlastOnLPC()) {
            // The modchip is on the XBlast OS bank since boot. The XBE can only have been started from one of the 2 others.
            switchBootBank(LPCmodSettings.OSsettings.activeBank == BNK256 ? BNK256 : BNK512);
        } else if (isXenium()) {
            switchBootBank(FlashBank_OSBank); // The one of the BIOS
        }

        // Exactly like BootModBios(): a 1.6 with a Xenium turned off and on again with SMC_SCRATCH_RUN_DASHBOARD, and
        // without selecting the bank
        smcSkipBootAnimation(true);
        I2CRebootQuick();
    }
}

void PowerOffNoSave(void* ignored) {
    showStoppingDrive("Power off");
    I2CPowerOff();
}

void Restart_Xblast(void* ignored) {
    stopNetwork();
    BootStopUSB();
    BootResetAction();
}