// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * WebServerOps.c
 *
 * Net flash: starts and stops the network and the web server, then uses the file that was uploaded.
 * Also starts and stops the FTP server.
 * Was a part of ethernetif.c of lwIP.
 */

#include "WebServerOps.h"
#include "BootIde.h"
#include "BootVideo.h"
#include "EepromEditMenuActions.h"
#include "FlashDriver.h"
#include "FlashUi.h"
#include "FtpServer.h"
#include "HDDLockMenuActions.h"
#include "MenuActions.h"
#include "WebUpload.h"
#include "drivers/ethernet/forcedeth.h"
#include "drivers/usb/sys/xpad.h"
#include "ethernetif.h"
#include "httpd.h"
#include "lib/cromwell/cromString.h"
#include "lwip/dhcp.h"
#include "lwip/init.h"
#include "lwip/priv/tcp_priv.h"
#include "lwip/sys.h"
#include "lwip/timeouts.h"
#include "netif/etharp.h"
#include "statusMessages.h"
#include "stdlib.h"
#include "string.h"
#include "video.h"
#include "xblast/modchip/xblastDebug.h"
#include "xblast/settings/xblastSettingsDefs.h"
#include <stdint.h>

#define DHCP_TIMEOUT_MS 60000

// Time given to the browser to receive the end of the last page
#define SERVER_SHUTDOWN_TIMEOUT_MS 1000

// Several clients send at the same time, as much as the network card can keep
#define FTP_PACKETS_PER_LOOP 16

WebServerOps        currentWebServerOp;
NetworkState        currentNetworkState = NetworkState_Idle;

static bool         netFlashOver;   // The user wants to leave, or a file was uploaded
static uint8_t*     postProcessBuf; // The file, NULL if there's none
static uint32_t     postProcessBufSize;

static struct netif netif;
static uint32_t     dhcpStartTime;
static uint32_t     shutdownStartTime;
static uint32_t     connectionsTop; // Where the number of FTP connections is on the screen
static int          connectionsShown;

static void         setState(NetworkState state) {
    currentNetworkState = state;
    debugSPIPrint(DEBUG_LWIP, "Network state: %u\n", state);
}

static void checkQuitButtons(void) {
    if (risefall_xpad_BUTTON(TRIGGER_XPAD_KEY_B) == 1 || risefall_xpad_STATE(XPAD_STATE_BACK) == 1) {
        netFlashOver       = true;
        currentWebServerOp = WebServerOps_NoOp; // Don't attempt to flash anything
    }
}

static void startFtpServer(void) {
    if (ftpServerStart()) {
        printk("\n\nGo to 'ftp://%s' with an FTP client.", ip4addr_ntoa(&netif.ip_addr));
        printk("\nUser name: " FTP_USER "\nPassword: " FTP_PASSWORD);
    } else {
        printk("\n\nUnable to start the FTP server.");
    }
    printk("\n\nPress B or Back to stop (keyboard: Esc).\nFiles that aren't complete can be continued later.\n\n");
    connectionsTop   = VIDEO_CURSOR_POSY;
    connectionsShown = -1;
}

static void updateFtpServer(void) {
    for (int i = 1; i < FTP_PACKETS_PER_LOOP; i++) { // updateServer() took the first one
        ethernetif_input(&netif);
    }
    ftpServerPoll();

    if (ftpServerGetConnections() != connectionsShown) {
        connectionsShown = ftpServerGetConnections();
        BootVideoClearScreen(connectionsTop, connectionsTop + 16);
        VIDEO_CURSOR_POSX = vmode.xmargin + VIDEO_LEFT_MARGIN;
        VIDEO_CURSOR_POSY = connectionsTop;
        printk("Connections: %d", connectionsShown);
    }
}

static void startServerShutdown(void) {
    ftpServerStop();
    shutdownStartTime = sys_now();
    setState(NetworkState_ServerShuttingDown);
}

static ip4_addr_t toAddress(const uint8_t bytes[4]) {
    ip4_addr_t address;

    IP4_ADDR(&address, bytes[0], bytes[1], bytes[2], bytes[3]);
    return address;
}

// The one from the settings, without DHCP or when it doesn't answer
static void useStaticAddress(void) {
    const ip4_addr_t ip      = toAddress(LPCmodSettings.OSsettings.staticIP);
    const ip4_addr_t mask    = toAddress(LPCmodSettings.OSsettings.staticMask);
    const ip4_addr_t gateway = toAddress(LPCmodSettings.OSsettings.staticGateway);

    dhcp_stop(&netif); // Not necessary, but polite
    netif_set_addr(&netif, &ip, &mask, &gateway);
    dhcp_inform(&netif);
}

static void startInterface(void) {
    printk("\nTCP/IP initialization. ");
    lwip_init();
    cromwellSuccess();

    etharp_cleanup_netif(&netif); // What it knew about the network in the last session
    // The addresses are set later
    netif_add(&netif, IP4_ADDR_ANY4, IP4_ADDR_ANY4, IP4_ADDR_ANY4, NULL, ethernetif_init, ethernet_input);
    netif_set_up(&netif);

    if (LPCmodSettings.OSsettings.useDHCP) {
        printk("\nStarting DHCP. ");
        dhcp_start(&netif);
        cromwellSuccess();
        printk("\nPress B or Back to cancel (keyboard: Esc).");
        printk("\nAcquiring IP address. ");
        dhcpStartTime = sys_now();
        setState(NetworkState_DHCPStart);
    } else {
        useStaticAddress();
        setState(NetworkState_ServerInit);
    }
    netif_set_default(&netif);
}

static void waitForAddress(void) {
    ethernetif_input(&netif);
    checkQuitButtons();

    if (netFlashOver) {
        startServerShutdown();
    } else if (dhcp_supplied_address(&netif)) {
        cromwellSuccess();
        setState(NetworkState_ServerInit);
    } else if (sys_now() - dhcpStartTime > DHCP_TIMEOUT_MS) {
        useStaticAddress();
        cromwellWarning();
        setState(NetworkState_ServerInit);
    }
}

static void startWebServer(void) {
    printk("\n\nGo to 'http://%s' to flash your BIOS.\n", ip4addr_ntoa(&netif.ip_addr));
    httpd_init();
    printk("\n\nPress B or Back to quit net flash (keyboard: Esc).");
}

static void startServer(void) {
    if (currentWebServerOp == WebServerOps_FTP) {
        startFtpServer();
    } else {
        startWebServer();
    }
    setState(NetworkState_ServerRunning);
}

static void updateServer(void) {
    ethernetif_input(&netif);
    checkQuitButtons();
    if (webUploadIsOver()) {
        netFlashOver = true;
    }

    if (netFlashOver) {
        startServerShutdown();
    } else if (currentWebServerOp == WebServerOps_FTP) {
        updateFtpServer();
    }
}

static void shutDownServer(void) {
    // dhcp_stop() releases the address, which resets the connections that are still open.
    ethernetif_input(&netif);
    if (tcp_active_pcbs != NULL && sys_now() - shutdownStartTime < SERVER_SHUTDOWN_TIMEOUT_MS) {
        return;
    }
    // Nothing else frees them once the network is stopped
    while (tcp_active_pcbs != NULL) {
        tcp_abort(tcp_active_pcbs);
    }
    while (tcp_tw_pcbs != NULL) {
        tcp_abort(tcp_tw_pcbs);
    }

    dhcp_stop(&netif);
    eth_stop();
    setState(NetworkState_Cleanup);
}

static void waitForFlash(void) {
    if (currentWebServerOp != WebServerOps_BIOSFlash || Flash_getProgress().currentFlashOp == FlashOp_Idle) {
        setState(NetworkState_Idle);
    }
}

// One step. cromwellLoop() calls it all the time while the network is used.
void run_lwip(void) {
    switch (currentNetworkState) {
    case NetworkState_Idle:
        break;
    case NetworkState_Init:
        startInterface();
        break;
    case NetworkState_DHCPStart:
        waitForAddress();
        break;
    case NetworkState_ServerInit:
        startServer();
        break;
    case NetworkState_ServerRunning:
        updateServer();
        break;
    case NetworkState_ServerShuttingDown:
        shutDownServer();
        break;
    case NetworkState_Cleanup:
        waitForFlash();
        break;
    }

    sys_check_timeouts();
}

// Without waiting for open connections. For when the console isn't reset, everything else is.
void stopNetwork(void) {
    ftpServerStop();
    if (currentNetworkState != NetworkState_Idle) {
        dhcp_stop(&netif);
    }
    eth_stop();
    currentNetworkState = NetworkState_Idle;
}

void startNetFlash(WebServerOps flashType) {
    if (currentNetworkState != NetworkState_Idle) {
        // Previous session is not completely stopped yet.
        dhcp_stop(&netif);
    }

    // lwIP expects these to be NULL when it starts, but doesn't do it again for a second session
    tcp_bound_pcbs              = NULL;
    tcp_listen_pcbs.listen_pcbs = NULL;
    tcp_active_pcbs             = NULL;
    tcp_tw_pcbs                 = NULL;
    netif_list                  = NULL;
    netif_default               = NULL;
    udp_pcbs                    = NULL;

    currentWebServerOp          = flashType;
    postProcessBuf              = NULL;
    postProcessBufSize          = 0;
    netFlashOver                = false;
    webUploadReset();
    setState(NetworkState_Init);
}

bool newPostProcessData(const uint8_t* buf, uint32_t size) {
    if (postProcessBuf != NULL) { // There's already one
        return false;
    }

    postProcessBuf = malloc(size);
    if (postProcessBuf == NULL) {
        return false;
    }
    memcpy(postProcessBuf, buf, size);
    postProcessBufSize = size;

    return true;
}

// With the EEPROM that was uploaded. Asks first, and shows the password.
static void changeDriveLock(const int driveId) {
    const EEPROMDATA* source = (const EEPROMDATA*)postProcessBuf;

    if (hasDrivePassword(driveId)) { // Already locked
        UnlockHDD(driveId, true, source);
    } else {
        LockHDD(driveId, true, source);
    }
}

static void useUploadedFile(void) {
    BootVideoClearScreen(0, 0xffff);
    switch (currentWebServerOp) {
    case WebServerOps_BIOSFlash:
        FlashFileFromBuffer(postProcessBuf, postProcessBufSize, false);
        break;
    case WebServerOps_EEPROMFlash:
        loadEEPROMImage(postProcessBuf, postProcessBufSize, true);
        UIFooter();
        break;
    case WebServerOps_HDD0Lock:
        changeDriveLock(0);
        break;
    case WebServerOps_HDD1Lock:
        changeDriveLock(1);
        break;
    default:
        break;
    }
}

bool netflashPostProcess(void) {
    if (netFlashOver == false) {
        return false;
    }

    if (postProcessBuf != NULL && currentWebServerOp != WebServerOps_NoOp) { // Otherwise it was cancelled
        useUploadedFile();
    }

    free(postProcessBuf);
    postProcessBuf     = NULL;
    postProcessBufSize = 0;
    return true;
}
