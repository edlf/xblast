/*
 * system.c
 *
 *  Created on: Jan 30, 2017
 *      Author: cromwelldev
 */

#include "WebServerOps.h"
#include "boot.h"
#include "lib/LPCMod/BootLCD.h"
#include "lib/LPCMod/LCDRingBuffer.h"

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
