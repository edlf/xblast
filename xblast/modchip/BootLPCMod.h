/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/


#ifndef _BootLPCMod_H_
#define _BootLPCMod_H_

#include "config.h"
#include "lpcmod_v1.h"
#include "xblast/settings/xblastSettingsDefs.h"
#include "xblastDebug.h"
#include <stdbool.h>


// Globals to save value of LPC register
extern uint8_t   xF70ELPCRegister;
extern uint8_t   x00FFLPCRegister;

extern bool      TSOPRecoveryMode;

extern FlashBank currentFlashBank;
extern uint8_t   A19controlModBoot;

typedef struct __attribute__((packed)) _GenPurposeIOs {
    bool GPO3;
    bool GPO2;
    bool GPO1;
    bool GPO0;

    bool GPI1;
    bool GPI0;

    bool A19BufEn;

    bool EN_5V;
} _GenPurposeIOs; // byte-long struct.

extern _GenPurposeIOs GenPurposeIOs;

uint16_t              LPCMod_HW_rev(void);
void                  LPCMod_ReadIO(struct _GenPurposeIOs* GPIOstruct);
int                   LPCMod_ReadJPGFromHDD(const char* jpgFilename);
void                  LPCMod_WriteIO(uint8_t port, uint8_t value);
void                  LPCMod_FastWriteIO(uint8_t port, uint8_t value);
void                  LPCMod_WriteGenPurposeIOs(void);

void                  quickboot(uint8_t bank);

void                  selectFlashBank(FlashBank bank);
void                  switchOSBank(FlashBank bank);
void                  switchBootBank(FlashBank bank);
void                  driveTSOPBank(FlashBank bank);
void                  setTSOPBootBank(FlashBank bank);

void                  WriteToIO(uint16_t address, uint8_t data);
uint8_t               ReadFromIO(uint16_t address);

#endif // _BootLPCMod_H_
