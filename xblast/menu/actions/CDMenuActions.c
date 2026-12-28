// SPDX-License-Identifier: GPL-2.0-or-later

#include "CDMenuActions.h"
#include "i2c.h"

void CDEject(void* whatever) {
    smcWrite(SMC_REG_TRAY, SMC_TRAY_EJECT);
}

void CDInject(void* whatever) {
    smcWrite(SMC_REG_TRAY, SMC_TRAY_CLOSE);
}
