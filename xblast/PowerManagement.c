// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * PowerManagement.c
 *
 *  Created on: Dec 11, 2016
 *      Author: cromwelldev
 */

#include "PowerManagement.h"
#include "BootEEPROM.h"
#include "BootFATX.h"
#include "BootIde.h"
#include "BootVideo.h"
#include "FlashUi.h"
#include "HDDFormatMenuActions.h"
#include "HDDSpeedTest.h"
#include "MenuActions.h"
#include "ModchipRegisters.h"
#include "WebServerOps.h"
#include "XBlastScriptMenuActions.h"
#include "drivers/usb/sys/BootUSB.h"
#include "i2c.h"
#include "lib/misc/print.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/modchip/ModchipBanks.h"
#include "xblast/modchip/ModchipControl.h"
#include "xblast/scriptEngine/xblastScriptEngine.h"
#include <stdlib.h>

void stopDevices(void) {
    stopNetwork();
    BootStopUSB();
}

// The script gets the number of the bank that's about to boot
static void runBankScript(int bank) {
    FATXFILEINFO file;

    if (xblastSettings.OSsettings.runBankScript && loadScriptFromHDD("\\XBlast\\scripts\\bank.script", &file)) {
        runScript(file.buffer, file.fileSize, 1, &bank);
        free(file.buffer);
    }
}

void assertBankScriptExecBankBoot(void* data) {
    const uint8_t bank = *(uint8_t*)data;

    runBankScript(bank);
    BootModBios(bank);
}

void assertBankScriptExecTSOPBoot(void* data) {
    const uint8_t bank = *(uint8_t*)data;

    runBankScript(bank);
    BootOriginalBios(bank);
}

// Booting Original Bios
void BootOriginalBios(FlashBank bank) {
    if (SaveXBlastOSSettings()) {
        assertWriteEEPROM();
        stopDevices();

        if (isXBlastCompatible()) {
            if (getMotherboardRevision() == XboxMotherboardRevision_1_6 || getMotherboardRevision() == XboxMotherboardRevision_UNKNOWN) {
                switchBootBank(OSKILLMOD); // switch to original bios. Mute modchip.
            } else {
                switchBootBank(bank); // switch to original bios but modchip listen to LPC commands.
            }

            smcSkipBootAnimation(false);
        } else if (hasUserBanks()) {
            switchBootBank(FlashBank_FullTSOPBank); // Same on every Xbox revision
            smcSkipBootAnimation(false);
        } else {
            smcSkipBootAnimation(true);
        }

        smcRebootQuick();
    }
}

// Booting bank Modbios
void BootModBios(FlashBank bank) {
    if (SaveXBlastOSSettings()) {
        assertWriteEEPROM();
        switchBootBank(bank);

        stopDevices();

        if (isXBE() == false || isXBlastOnTSOP()) {
            smcSkipBootAnimation(false);
        } else {
            smcSkipBootAnimation(true);
        }

        smcRebootQuick();
    }
}

bool canPowerDown(void) {
    FlashProgress progress = Flash_getProgress();
    return progress.currentFlashOp == FlashOp_Idle && isFormatting() == false && isTestingWrites() == false;
}

void showStoppingDrive(const char* title) {
    bool hasHardDrive = false;

    for (int i = 0; i < 2; i++) {
        hasHardDrive |= isHardDrive(i);
    }
    if (hasHardDrive && canPowerDown()) {
        UiHeader(title);
        textColor = getTheme()->text;
        centerScreenPrintk(textY, "\nStopping the hard drive...");
    }
}
