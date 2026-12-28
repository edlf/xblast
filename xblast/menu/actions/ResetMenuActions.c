/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/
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

void SlowReboot(void *ignored) {
    if (SaveXBlastOSSettings()) {
        assertWriteEEPROM();
        BootStopUSB();
        I2CRebootSlow();
    }
}

void QuickReboot(void *ignored) {
    if (SaveXBlastOSSettings()) {
        assertWriteEEPROM();
        BootStopUSB();
        I2CRebootQuick();
    }
}

void PowerOff(void *ignored) {
    if (SaveXBlastOSSettings()) {
        assertWriteEEPROM();
        I2CPowerOff();
    }
}

void SlowRebootNoSave(void *ignored) {
    BootStopUSB();
    I2CRebootSlow();
}

void QuickRebootNoSave(void *ignored) {
    BootStopUSB();
    I2CRebootQuick();
}

// Only makes sense when started from the XBE. The kernel is gone by now, so reboot into the BIOS we came from.
void ReturnToDashboard(void *ignored) {
    if (canPowerDown() && SaveXBlastOSSettings()) {
        assertWriteEEPROM();
        BootStopUSB();

        if (isXBlastOnLPC()) {
            // The modchip is on the XBlast OS bank since boot. The XBE can only have been started from one of the 2 others.
            switchBootBank(LPCmodSettings.OSsettings.activeBank == BNK256 ? BNK256 : BNK512);
        }

        // Kernel scratch register: 0x04 = skip boot animation, 0x08 = run dashboard even if there's a disc.
        I2CTransmitWord(0x10, 0x1b0c);
        I2CRebootQuick();
    }
}

void PowerOffNoSave(void *ignored) {
    I2CPowerOff();
}

void Restart_Xblast(void *ignored) {
    stopNetwork();
    BootStopUSB();
    BootResetAction();
}