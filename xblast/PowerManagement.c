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
#include "MenuActions.h"
#include "XBlastScriptMenuActions.h"
#include "drivers/usb/sys/BootUSB.h"
#include "i2c.h"
#include "lib/cromwell/cromString.h"
#include "lpcmod_v1.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/modchip/BootLPCMod.h"
#include "xblast/scriptEngine/xblastScriptEngine.h"
#include <stdlib.h>

// The script gets the number of the bank that's about to boot
static void runBankScript(int bank) {
    FATXFILEINFO file;

    if (LPCmodSettings.OSsettings.runBankScript && loadScriptFromHDD("\\XBlast\\scripts\\bank.script", &file)) {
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
        BootStopUSB();

        if (fHasHardware == MODCHIP_ID_V1 || fHasHardware == MODCHIP_ID_XT || fHasHardware == MODCHIP_ID_V1_TSOP || fHasHardware == MODCHIP_ID_XT_TSOP) {
            if (getMotherboardRevision() == XboxMotherboardRevision_1_6 || getMotherboardRevision() == XboxMotherboardRevision_UNKNOWN) {
                switchBootBank(KILL_MOD); // switch to original bios. Mute modchip.
            } else {
                switchBootBank(bank); // switch to original bios but modchip listen to LPC commands.
            }

            smcSkipBootAnimation(false);
        } else if (isXenium()) {
            switchBootBank(FlashBank_FullTSOPBank); // Same on every Xbox revision
            smcSkipBootAnimation(false);
        } else {
            smcSkipBootAnimation(true);
        }

        I2CRebootQuick();
    }
}

// Booting bank Modbios
void BootModBios(FlashBank bank) {
    if (SaveXBlastOSSettings()) {
        assertWriteEEPROM();
        switchBootBank(bank);

        BootStopUSB();

        if (isXBE() == false || fHasHardware == MODCHIP_ID_V1_TSOP || fHasHardware == MODCHIP_ID_XT_TSOP) {
            smcSkipBootAnimation(false);
        } else {
            smcSkipBootAnimation(true);
        }

        I2CRebootQuick();
    }
}

bool canPowerDown(void) {
    FlashProgress progress = Flash_getProgress();
    return (progress.currentFlashOp == FlashOp_Idle);
}

void showStoppingDrive(const char* title) {
    bool hasHardDrive = false;

    for (int i = 0; i < 2; i++) {
        hasHardDrive |= tsaHarddiskInfo[i].m_fDriveExists && tsaHarddiskInfo[i].m_fAtapi == 0;
    }
    if (hasHardDrive && canPowerDown()) {
        UiHeader(title);
        VIDEO_ATTR = COLOR_WHITE;
        centerScreenPrintk(VIDEO_CURSOR_POSY, "\nStopping the hard drive...");
    }
}
