/*
 * WebServerOps.c
 *
 * Net flash: starts and stops the network and the web server, then uses the file that was uploaded.
 * Was a part of ethernetif.c of lwIP.
 */

#include "WebServerOps.h"
#include "BootIde.h"
#include "EepromEditMenuActions.h"
#include "FlashDriver.h"
#include "FlashUi.h"
#include "HDDMenuActions.h"
#include "MenuActions.h"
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
#include "xblast/modchip/xblastDebug.h"
#include "xblast/settings/xblastSettingsDefs.h"
#include <stdint.h>

bool                   netFlashOver;
WebServerOps           currentWebServerOp;
unsigned char         *postProcessBuf;
unsigned int           postProcessBufSize;

NetworkState           currentNetworkState = NetworkState_Idle;
static struct ip4_addr ipaddr, netmask, gw;
static struct netif   *netif   = NULL;
static int             divisor = 0;
static uint32_t        shutdownStartTime;

/* Time given to the browser to receive the end of the last page */
#define SERVER_SHUTDOWN_TIMEOUT_MS 1000

void       eth_stop(void);

static int ebd_wait(uint16_t time) {
    unsigned long        delay_ticks;
    static unsigned long start_ticks = 0;
    extern unsigned long currticks(void);

    delay_ticks = time * 3579;
    if (start_ticks == 0)
        start_ticks = currticks();

    unsigned long ticks = currticks() - start_ticks;
    if (ticks > delay_ticks) {
        start_ticks = 0;
        return 1; // Delay's over
    }

    return 0; // not finished
}

static bool quitRequested(void) {
    if (risefall_xpad_BUTTON(TRIGGER_XPAD_KEY_B) == 1 || risefall_xpad_STATE(XPAD_STATE_BACK) == 1) {
        netFlashOver       = true;
        currentWebServerOp = WebServerOps_NoOp; // Don't attempt to flash anything
        return true;
    }

    return false;
}

static void startServerShutdown(void) {
    shutdownStartTime   = sys_now();
    currentNetworkState = NetworkState_ServerShuttingDown;
    debugSPIPrint(DEBUG_LWIP, "currentNetworkState == NetworkState_ServerShuttingDown\n");
}

void run_lwip(void) {

    switch (currentNetworkState) {
    case NetworkState_Idle:

        break;
    case NetworkState_Init:
        printk("\n            TCP/IP initialization. ");
        lwip_init();
        cromwellSuccess();

        netif = netif_find("eb"); // Trying to find previously configured network interface

        if (netif == NULL) {
            debugSPIPrint(DEBUG_LWIP, "No configured network interface found. Creating one.\n");
            netif = (struct netif *)malloc(sizeof(struct netif));
            // Will never be removed for entire duration of program execution so no free()...

            // These will be overwritten by DHCP anyway if need be.
            IP4_ADDR(&gw, 0, 0, 0, 0);
            IP4_ADDR(&ipaddr, 0, 0, 0, 0);
            IP4_ADDR(&netmask, 0, 0, 0, 0);

            netif_add(netif, &ipaddr, &netmask, &gw, NULL, ethernetif_init, ethernet_input);
        } else {
            debugSPIPrint(DEBUG_LWIP, "Found previously configured network interface.\n");
        }

        netif_set_up(netif);

        if (LPCmodSettings.OSsettings.useDHCP) {
            // Re-run DHCP discover anyways just in case lease was revoked.
            printk("\n            Starting DHCP. ");
            dhcp_start(netif);
            cromwellSuccess();
            printk("\n            Press B or Back to cancel (keyboard: Esc).");
            printk("\n            Acquiring IP address. ");
            currentNetworkState = NetworkState_DHCPStart;
            debugSPIPrint(DEBUG_LWIP, "currentNetworkState == NetworkState_DHCPStart\n");
        } else {
            // Not necessary, but polite.
            dhcp_stop(netif);
            IP4_ADDR(&gw, LPCmodSettings.OSsettings.staticGateway[0],
                     LPCmodSettings.OSsettings.staticGateway[1],
                     LPCmodSettings.OSsettings.staticGateway[2],
                     LPCmodSettings.OSsettings.staticGateway[3]);
            IP4_ADDR(&ipaddr, LPCmodSettings.OSsettings.staticIP[0],
                     LPCmodSettings.OSsettings.staticIP[1],
                     LPCmodSettings.OSsettings.staticIP[2],
                     LPCmodSettings.OSsettings.staticIP[3]);
            IP4_ADDR(&netmask, LPCmodSettings.OSsettings.staticMask[0],
                     LPCmodSettings.OSsettings.staticMask[1],
                     LPCmodSettings.OSsettings.staticMask[2],
                     LPCmodSettings.OSsettings.staticMask[3]);
            netif_set_addr(netif, &ipaddr, &netmask, &gw);

            dhcp_inform(netif);

            currentNetworkState = NetworkState_ServerInit;
            debugSPIPrint(DEBUG_LWIP, "currentNetworkState == NetworkState_ServerInit\n");
        }
        netif_set_default(netif);
        break;
    case NetworkState_DHCPStart:
        ethernetif_input(netif);

        if (quitRequested()) {
            startServerShutdown();
            break;
        }

        if (ebd_wait(TCP_TMR_INTERVAL)) {
            if (divisor++ == 60 * 4) // 1 minute timeout before forfeiting
            {
                if (dhcp_supplied_address(netif) == false) {
                    // Not necessary, but polite.
                    dhcp_stop(netif);
                    IP4_ADDR(&gw, LPCmodSettings.OSsettings.staticGateway[0],
                             LPCmodSettings.OSsettings.staticGateway[1],
                             LPCmodSettings.OSsettings.staticGateway[2],
                             LPCmodSettings.OSsettings.staticGateway[3]);
                    IP4_ADDR(&ipaddr, LPCmodSettings.OSsettings.staticIP[0],
                             LPCmodSettings.OSsettings.staticIP[1],
                             LPCmodSettings.OSsettings.staticIP[2],
                             LPCmodSettings.OSsettings.staticIP[3]);
                    IP4_ADDR(&netmask, LPCmodSettings.OSsettings.staticMask[0],
                             LPCmodSettings.OSsettings.staticMask[1],
                             LPCmodSettings.OSsettings.staticMask[2],
                             LPCmodSettings.OSsettings.staticMask[3]);
                    netif_set_addr(netif, &ipaddr, &netmask, &gw);

                    dhcp_inform(netif);
                }
                divisor             = 0;
                currentNetworkState = NetworkState_ServerInit;
                cromwellWarning();
                debugSPIPrint(DEBUG_LWIP, "currentNetworkState == NetworkState_ServerInit\n");
            }
        }

        if (dhcp_supplied_address(netif)) {
            currentNetworkState = NetworkState_ServerInit;
            cromwellSuccess();
            debugSPIPrint(DEBUG_LWIP, "currentNetworkState == NetworkState_ServerInit\n");
        }
        break;
    case NetworkState_ServerInit:
        printk("\n\n            Go to 'http://%u.%u.%u.%u' to flash your BIOS.\n",
               ((netif->ip_addr.addr) & 0xff),
               ((netif->ip_addr.addr) >> 8 & 0xff),
               ((netif->ip_addr.addr) >> 16 & 0xff),
               ((netif->ip_addr.addr) >> 24 & 0xff));

        httpd_init();

        printk("\n\n            Press B or Back to quit net flash (keyboard: Esc).");

        currentNetworkState = NetworkState_ServerRunning;
        debugSPIPrint(DEBUG_LWIP, "currentNetworkState == NetworkState_ServerRunning\n");
        break;
    case NetworkState_ServerRunning:
        ethernetif_input(netif);

        quitRequested();

        if (netFlashOver == true) {
            startServerShutdown();
        }
        break;
    case NetworkState_ServerShuttingDown:
        // dhcp_stop() releases the address, which resets the connections that are still open.
        ethernetif_input(netif);
        if (tcp_active_pcbs != NULL && sys_now() - shutdownStartTime < SERVER_SHUTDOWN_TIMEOUT_MS) {
            break;
        }

        dhcp_stop(netif);
        eth_stop();
        currentNetworkState = NetworkState_Cleanup;
        debugSPIPrint(DEBUG_LWIP, "currentNetworkState == NetworkState_Cleanup\n");
        break;
    case NetworkState_Cleanup:
        switch (currentWebServerOp) {
        case WebServerOps_BIOSFlash: {
            FlashProgress flashProgress = Flash_getProgress();
            if (flashProgress.currentFlashOp == FlashOp_Idle) {
                currentNetworkState = NetworkState_Idle;
            }
        } break;
        default:
            currentNetworkState = NetworkState_Idle;
            break;
        }
        break;
    }

    sys_check_timeouts();
}

// Without waiting for open connections. For when the console isn't reset, everything else is.
void stopNetwork(void) {
    if (currentNetworkState != NetworkState_Idle && netif != NULL) {
        dhcp_stop(netif);
    }
    eth_stop();
    currentNetworkState = NetworkState_Idle;
}

void startNetFlash(WebServerOps flashType) {
    if (currentNetworkState != NetworkState_Idle && netif != NULL) {
        // Previous session is not completely stopped yet.
        dhcp_stop(netif);
    }

    currentWebServerOp          = flashType;
    // Init a couple of Lwip globals because they seem to assume declared pointers are set to NULL by default.
    // From tcp.c
    tcp_bound_pcbs              = NULL;
    tcp_listen_pcbs.listen_pcbs = NULL;
    tcp_active_pcbs             = NULL;
    tcp_tw_pcbs                 = NULL;
    // tcp_tmp_pcb = NULL; //Not needed anymore in 2.0.0

    // from netif.c
    netif_list                  = NULL;
    netif_default               = NULL;

    // From udp.c
    udp_pcbs                    = NULL;

    divisor                     = 0;
    currentNetworkState         = NetworkState_Init;
    postProcessBuf              = NULL;
    postProcessBufSize          = 0;
    netFlashOver                = false;
    debugSPIPrint(DEBUG_LWIP, "currentNetworkState == NetworkState_Init\n");
}

bool newPostProcessData(WebServerOps op, const unsigned char *buf, unsigned int size) {
    // op param will be used in the future
    // Maybe chain up operations?

    // Do not overwrite a pending operation
    if (postProcessBuf != NULL || postProcessBufSize != 0) {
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

bool netflashPostProcess(void) {
    extern void ClearScreen(void);

    if (netFlashOver) {
        switch (currentWebServerOp) {
        case WebServerOps_BIOSFlash:
            ClearScreen();
            FlashFileFromBuffer(postProcessBuf, postProcessBufSize, false);
            break;
        case WebServerOps_EEPROMFlash:
            ClearScreen();
            updateEEPROMEditBufferFromInputBuffer(postProcessBuf, postProcessBufSize, true);
            UIFooter();
            break;
        case WebServerOps_HDD0Lock:
            ClearScreen();

            if ((tsaHarddiskInfo[0].m_securitySettings & 0x0002) == 0x0002) // Drive is already locked
            {
                UnlockHDD(0, 0, postProcessBuf, false); // Attempt Unlock only if SECURITY_UNLOCK was successful.
            } else {
                LockHDD(0, 0, postProcessBuf);
            }
            break;
        case WebServerOps_HDD1Lock:
            ClearScreen();

            if ((tsaHarddiskInfo[1].m_securitySettings & 0x0002) == 0x0002) // Drive is already locked
            {
                UnlockHDD(1, 1, postProcessBuf, false); // Attempt Unlock only if SECURITY_UNLOCK was successful.
            } else {
                LockHDD(1, 1, postProcessBuf);
            }
            break;
        case WebServerOps_NoOp:
            break;
        default:
            break;
        }

        free(postProcessBuf);
        postProcessBuf     = NULL;
        postProcessBufSize = 0;

        return true;
    }

    return false;
}
