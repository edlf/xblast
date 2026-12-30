// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * WebServerOps.h
 *
 *  Created on: Oct 8, 2016
 *      Author: cromwelldev
 */

#ifndef LWIP_WEBSERVEROPS_H_
#define LWIP_WEBSERVEROPS_H_

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    NetworkState_Idle,
    NetworkState_Init,
    NetworkState_DHCPStart, // Waits for an address
    NetworkState_ServerInit,
    NetworkState_ServerRunning,
    NetworkState_ServerShuttingDown, // Waits for the connections to close
    NetworkState_Cleanup             // Waits for the flash
} NetworkState;

typedef enum {
    WebServerOps_BIOSFlash   = 0U,
    WebServerOps_EEPROMFlash = 1U,
    WebServerOps_HDD0Lock    = 2U,
    WebServerOps_HDD1Lock    = 3U,
    WebServerOps_FTP         = 4U,
    WebServerOps_NoOp        = 0xFF
} WebServerOps;

void                startNetFlash(WebServerOps flashType);
void                stopNetwork(void);
// Keeps a copy of the file for netflashPostProcess(). Returns false if it can't.
bool                newPostProcessData(const uint8_t* buf, uint32_t size);
bool                netflashPostProcess(void);
void                run_lwip(void);

extern NetworkState currentNetworkState;
extern WebServerOps currentWebServerOp;

#endif /* LWIP_WEBSERVEROPS_H_ */
