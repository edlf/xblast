// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef _BootLPCMod_H_
#define _BootLPCMod_H_

#include "config.h"
#include "lpcmod_v1.h"
#include "xblast/settings/xblastSettingsDefs.h"
#include "xblastDebug.h"
#include <stdbool.h>


extern uint8_t   x00FFLPCRegister; // What it contained at boot

extern bool      TSOPRecoveryMode;

extern FlashBank currentFlashBank;
extern uint8_t   A19controlModBoot;

// The pins of an XBlast Lite, and what it controls
typedef struct __attribute__((packed)) _GenPurposeIOs {
    bool GPO3; // Outputs
    bool GPO2;
    bool GPO1;
    bool GPO0;

    bool GPI1; // Inputs
    bool GPI0;

    bool A19BufEn; // It drives the A19 line of the TSOP

    bool EN_5V; // Power of the LCD
} _GenPurposeIOs;

extern _GenPurposeIOs GenPurposeIOs; // What was last read or written

void                  LPCMod_ReadIO(void); // Into GenPurposeIOs
void                  LPCMod_WriteGenPurposeIOs(void);
// Changes the outputs that are set in port, to the same bits of value. Bit 0 is GPO0, bit 3 is GPO3.
void                  LPCMod_WriteIO(uint8_t port, uint8_t value);
void                  LPCMod_FastWriteIO(uint8_t port, uint8_t value); // Without reading the other ones first

void                  quickboot(uint8_t bank);

void                  selectFlashBank(FlashBank bank);
void                  switchOSBank(FlashBank bank);
void                  switchBootBank(FlashBank bank);
void                  driveTSOPBank(FlashBank bank);
void                  setTSOPBootBank(FlashBank bank);

void                  WriteToIO(uint16_t address, uint8_t data);
uint8_t               ReadFromIO(uint16_t address);

#endif // _BootLPCMod_H_
