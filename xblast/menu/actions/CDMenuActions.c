/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#include "CDMenuActions.h"
#include "i2c.h"

void CDEject(void* whatever) {
    smcWrite(SMC_REG_TRAY, SMC_TRAY_EJECT);
}

void CDInject(void* whatever) {
    smcWrite(SMC_REG_TRAY, SMC_TRAY_CLOSE);
}
