/*
 * system.c
 *
 *  Created on: Jan 30, 2017
 *      Author: cromwelldev
 */

#include "WebServerOps.h"
#include "drivers/usb/sys/BootUSB.h"
#include "xblast/modchip/BootLCD.h"
#include "xblast/modchip/LCDRingBuffer.h"

unsigned char cromwellLoop(void) {
    if (currentNetworkState != NetworkState_Idle) {
        run_lwip();
    }

    if (xLCD.enable) {
        updateLCDRingBuffer();
    }

    USBPoll();

    // debugSPIPrint loop
    // LCD loop

    return 1;
}
