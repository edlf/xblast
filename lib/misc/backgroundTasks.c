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
#include "drivers/video/ScreenSaver.h"
#include "i2c.h"
#include "threads.h"
#include "xblast/modchip/LCDRingBuffer.h"
#include <stddef.h>

void runBackgroundTasks(void) {
    if (getCurrentThread() != NULL) { // The main loop does the rest
        yieldThread();
        return;
    }

    smcPowerOffIfRequested();

    if (currentNetworkState != NetworkState_Idle) {
        run_lwip();
    }

    updateLCDRingBuffer();

    USBPoll();
    updateScreenSaver();
}
