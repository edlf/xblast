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
    NetworkState_CardStart,
    NetworkState_CardFailed,
    // The card is used by lwIP from here on
    NetworkState_WaitingForAddress,
    NetworkState_Ready, // Has an address, but no server is open
    NetworkState_ServerRunning,
    NetworkState_ServerShuttingDown // Waits for the connections to close
} NetworkState;

typedef enum {
    WebServerOps_BIOSFlash   = 0U,
    WebServerOps_EEPROMFlash = 1U,
    WebServerOps_HDD0Lock    = 2U,
    WebServerOps_HDD1Lock    = 3U,
    WebServerOps_FTP         = 4U,
    WebServerOps_NoOp        = 0xFF
} WebServerOps;

// Turns the network on or off in the background, like the settings say. Also after they changed. Can be called all the time.
void                updateNetwork(void);
// A few words for the main menu, or the IP address. Empty if the network is off. Only valid until the next call.
const char*         getNetworkStatus(void);
// Without waiting for open connections. Has to be called before anything else gets the console or the RAM.
void                stopNetwork(void);
// Opens a server, once there's an address. Shows on the screen what is going on.
void                startNetFlash(WebServerOps flashType);
// Keeps a copy of the file for netflashPostProcess(). Returns false if it can't.
bool                newPostProcessData(const uint8_t* buf, uint32_t size);
// Uses the file. Returns false until the user leaves or a file was uploaded.
bool                netflashPostProcess(void);
void                run_lwip(void);

extern NetworkState currentNetworkState;
extern WebServerOps currentWebServerOp;

#endif /* LWIP_WEBSERVEROPS_H_ */
