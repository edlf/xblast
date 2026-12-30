// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * backgroundTasks.c
 *
 *  Created on: Jan 30, 2017
 *      Author: cromwelldev
 */

#include "backgroundTasks.h"
#include "WebServerOps.h"
#include "drivers/usb/sys/BootUSB.h"
#include "i2c.h"
#include "xblast/modchip/BootLCD.h"
#include "xblast/modchip/LCDRingBuffer.h"

void runBackgroundTasks(void) {
    smcPowerOffIfRequested();

    if (currentNetworkState != NetworkState_Idle) {
        run_lwip();
    }

    if (xLCD.enable) {
        updateLCDRingBuffer();
    }

    USBPoll();
}
