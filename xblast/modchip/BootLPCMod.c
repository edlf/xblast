// SPDX-License-Identifier: GPL-2.0-or-later

#include "BootLPCMod.h"
#include "ModchipBanks.h"
#include "Modxo.h"
#include "Xenium.h"
#include "drivers/usb/sys/BootUSB.h"
#include "i2c.h"
#include "ioports.h"
#include "lib/time/timeManagement.h"
#include "lpcmod_v1.h"
#include "stdio.h"
#include "string.h"
#include "xblast/HardwareIdentifier.h"

uint8_t          x00FFLPCRegister;

bool             TSOPRecoveryMode;

FlashBank        currentFlashBank; // Bank selected in the flash menu. Not always the active one, see selectFlashBank().
// Register value that gives back the TSOP bank the console booted from. NoBank as long as we didn't drive the A19 line.
static FlashBank TSOPBootBank = FlashBank_NoBank;
uint8_t          A19controlModBoot;

_GenPurposeIOs   GenPurposeIOs;

void             LPCMod_ReadIO(void) {
    uint8_t value = 0;

    if (isPureXBlast()) { // Others probably return 0xff
        value = ReadFromIO(XBLAST_IO);
    }

    GenPurposeIOs.GPO3     = value & IO_GPO3;
    GenPurposeIOs.GPO2     = value & IO_GPO2;
    GenPurposeIOs.GPO1     = value & IO_GPO1;
    GenPurposeIOs.GPO0     = value & IO_GPO0;
    GenPurposeIOs.GPI1     = value & IO_GPI1;
    GenPurposeIOs.GPI0     = value & IO_GPI0;
    GenPurposeIOs.A19BufEn = value & IO_A19_CONTROL;
    GenPurposeIOs.EN_5V    = value & IO_ENABLE_5V;
}

void LPCMod_FastWriteIO(uint8_t port, uint8_t value) {
    if (port & 0x08) {
        GenPurposeIOs.GPO3 = value & 0x08;
    }
    if (port & 0x04) {
        GenPurposeIOs.GPO2 = value & 0x04;
    }
    if (port & 0x02) {
        GenPurposeIOs.GPO1 = value & 0x02;
    }
    if (port & 0x01) {
        GenPurposeIOs.GPO0 = value & 0x01;
    }

    LPCMod_WriteGenPurposeIOs();
}

void LPCMod_WriteIO(uint8_t port, uint8_t value) {
    LPCMod_ReadIO();
    LPCMod_FastWriteIO(port, value);
}

void LPCMod_WriteGenPurposeIOs(void) {
    uint8_t value = 0;

    if (GenPurposeIOs.GPO3) {
        value |= IO_GPO3;
    }
    if (GenPurposeIOs.GPO2) {
        value |= IO_GPO2;
    }
    if (GenPurposeIOs.GPO1) {
        value |= IO_GPO1;
    }
    if (GenPurposeIOs.GPO0) {
        value |= IO_GPO0;
    }
    if (GenPurposeIOs.EN_5V) {
        value |= IO_ENABLE_5V;
    }
    WriteToIO(XBLAST_IO, value);
}

void quickboot(uint8_t bank) {
    if (isTSOPBank(bank) == false) {
        debugSPIPrint(DEBUG_BOOT_LOG, "Booting XBlast flash bank\n");
    } else {
        debugSPIPrint(DEBUG_BOOT_LOG, "Booting TSOP flash bank\n");
        if (getMotherboardRevision() == XboxMotherboardRevision_1_6 || getMotherboardRevision() == XboxMotherboardRevision_UNKNOWN) {
            bank = OSKILLMOD; // Otherwise the modchip keeps listening to the LPC bus
        }
    }
    switchBootBank(bank);
    smcSkipBootAnimation(false);
    BootStopUSB();
    I2CRebootQuick();
    while (1)
        ;
}

// Select the bank to flash. The hardware is only switched to it while flashing.
void selectFlashBank(FlashBank bank) {
    if (isXBlastCompatible() || hasUserBanks()) {
        currentFlashBank = bank;
    }
}

// The bank that XBlast OS reads or writes. Goes back to the one we booted from with FlashBank_OSBank.
void switchOSBank(FlashBank bank) {
    if (isXBlastOnLPC()) {
        WriteToIO(XBLAST_CONTROL, bank);
    } else if (isXBlastOnTSOP()) {
        // Never write a modchip bank here, it would take the TSOP off the bus.
        if (bank == FlashBank_OSBank && TSOPBootBank != FlashBank_NoBank) {
            driveTSOPBank(TSOPBootBank);
        }
    } else if (isXenium()) {
        Xenium_selectBank(bank);
    } else if (isModxo()) {
        Modxo_selectBank(bank);
    }
}

// Drive (or release with FlashBank_FullTSOPBank) the A19 line of the TSOP. Only when running from TSOP.
void driveTSOPBank(FlashBank bank) {
    if (isXBlastOnTSOP()) {
        WriteToIO(XBLAST_CONTROL, bank);
    }
}

// Tell switchOSBank(FlashBank_OSBank) what to restore after driving the A19 line.
void setTSOPBootBank(FlashBank bank) {
    TSOPBootBank = bank;
}

// The bank to boot from. Only to call right before a reboot.
void switchBootBank(FlashBank bank) {
    if (isXBlastCompatible()) {
        uint8_t value = bank;

        if (isTSOPBank(bank) == false) {
            value |= A19controlModBoot; // Apply custom A19 control (if need be).
        }
        WriteToIO(XBLAST_CONTROL, value);
    } else if (isXenium()) {
        Xenium_selectBootBank(bank);
    } else if (isModxo()) {
        Modxo_selectBootBank(bank);
    }
}

void WriteToIO(uint16_t address, uint8_t data) {
    IoOutputByte(address, data);
}

uint8_t ReadFromIO(uint16_t address) {
    return IoInputByte(address);
}

#ifdef SPITRACE
// Through the pins of the modchip: GPO0 is the data, GPO1 the clock and GPO2 the chip select
static void sendTextSPI(const char* text) {
    for (; *text != '\0'; text++) {
        LPCMod_FastWriteIO(0x4, 0); // Chip select to 0
        for (int i = 7; i >= 0; i--) {
            LPCMod_FastWriteIO(0x3, (*text >> i) & 0x01); // Clock to 0, and the next bit
            LPCMod_FastWriteIO(0x2, 0x2);                 // Clock to 1
        }
        LPCMod_FastWriteIO(0x2, 0);   // Clock to 0
        LPCMod_FastWriteIO(0x4, 0x4); // Chip select to 1
    }
}

void printTextSPI(const char* functionName, char* buffer, ...) {
    char    text[300];
    va_list args;

    LPCMod_FastWriteIO(0x2, 0); // Clock to 0
    sendTextSPI("[");
    sendTextSPI(functionName);
    if (buffer != NULL) {
        va_start(args, buffer);
        vsprintf(text, buffer, args);
        va_end(args);
        sendTextSPI("] ");
        sendTextSPI(text);
    } else {
        sendTextSPI("]\n");
    }
    // Gives the Arduino time to catch up. Use more if characters are missing.
    wait_us_blocking(50);
}
#endif
