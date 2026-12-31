// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * WebServerOps.c
 *
 * The network: gets an address in the background, and keeps it until XBlast OS is left.
 * Net flash and FTP open their server on it, and close it again. Net flash then uses the file that was uploaded.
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
#include "lib/misc/print.h"
#include "lwip/dhcp.h"
#include "lwip/init.h"
#include "lwip/ip4_frag.h"
#include "lwip/priv/tcp_priv.h"
#include "lwip/sys.h"
#include "lwip/timeouts.h"
#include "netif/ethernet.h"
#include "statusMessages.h"
#include "stdlib.h"
#include "string.h"
#include "video.h"
#include "xblast/modchip/UserBanks.h"
#include "xblast/modchip/xblastDebug.h"
#include "xblast/settings/xblastSettingsDefs.h"
#include <stdint.h>

#define DHCP_TIMEOUT_MS 60000

// Something else took longer than this, like unlocking a drive. The router had no chance to answer.
#define LONG_WORK_MS 1000

// It can take 3 seconds to come up
#define LINK_TIMEOUT_MS 4000

// Time given to the browser to receive the end of the last page
#define SERVER_SHUTDOWN_TIMEOUT_MS 1000

// Several clients send at the same time, as much as the network card can keep
#define FTP_PACKETS_PER_LOOP 16

WebServerOps    currentWebServerOp;
NetworkState    currentNetworkState = NetworkState_Idle;

static bool     isPageOpen; // The user waits for a server, or uses it
static bool     isLinkMissingShown;
static uint32_t pageStartTime;
static bool     netFlashOver;   // The user wants to leave, or a file was uploaded
static uint8_t* postProcessBuf; // The file, NULL if there's none
static uint32_t postProcessBufSize;

// From the settings, when the network was started
typedef struct {
    uint8_t useDHCP;
    uint8_t ip[4];
    uint8_t mask[4];
    uint8_t gateway[4];
} AddressSettings;

static AddressSettings usedSettings;
static struct netif    netif;
static bool            isDhcpMissing; // The static address is used instead
static uint32_t        networkStartTime;
static uint32_t        dhcpStartTime, lastDhcpCheck;
static uint32_t        shutdownStartTime;
static uint32_t        connectionsTop; // Where the number of FTP connections is on the screen
static int             connectionsShown;

static void            setState(NetworkState state) {
    currentNetworkState = state;
    debugSPIPrint(DEBUG_LWIP, "Network state: %u\n", state);
}

static bool isCardUsed(void) {
    return currentNetworkState >= NetworkState_WaitingForAddress;
}

static void startFtpServer(void) {
    if (ftpServerStart()) {
        printk("\n\nGo to 'ftp://%s' with an FTP client.", ip4addr_ntoa(&netif.ip_addr));
        printk("\nUser name: " FTP_USER "\nPassword: " FTP_PASSWORD);
    } else {
        printk("\n\nUnable to start the FTP server.");
    }
    printk("\n\nPress B or Back to stop (keyboard: Esc).\nFiles that aren't complete can be continued later.\n\n");
    connectionsTop   = textY;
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
        textX = vmode.xmargin + textLeftMargin;
        textY = connectionsTop;
        printk("Connections: %d", connectionsShown);
    }
}

static AddressSettings getAddressSettings(void) {
    AddressSettings result;

    result.useDHCP = xblastSettings.OSsettings.useDHCP != 0;
    memcpy(result.ip, xblastSettings.OSsettings.staticIP, sizeof(result.ip));
    memcpy(result.mask, xblastSettings.OSsettings.staticMask, sizeof(result.mask));
    memcpy(result.gateway, xblastSettings.OSsettings.staticGateway, sizeof(result.gateway));
    return result;
}

static ip4_addr_t toAddress(const uint8_t bytes[4]) {
    ip4_addr_t address;

    IP4_ADDR(&address, bytes[0], bytes[1], bytes[2], bytes[3]);
    return address;
}

// The one from the settings, without DHCP or when it doesn't answer
static void useStaticAddress(void) {
    const ip4_addr_t ip      = toAddress(usedSettings.ip);
    const ip4_addr_t mask    = toAddress(usedSettings.mask);
    const ip4_addr_t gateway = toAddress(usedSettings.gateway);

    dhcp_stop(&netif); // Not necessary, but polite
    netif_set_addr(&netif, &ip, &mask, &gateway);
    dhcp_inform(&netif);
}

static void restartDhcpTimeout(void) {
    dhcpStartTime = sys_now();
    lastDhcpCheck = dhcpStartTime;
}

static void startDhcp(void) {
    isDhcpMissing = false;
    restartDhcpTimeout();
    dhcp_start(&netif); // Waits for the link
    setState(NetworkState_WaitingForAddress);
}

static void startInterface(void) {
    lwip_init();
    // The addresses are set later
    netif_add(&netif, IP4_ADDR_ANY4, IP4_ADDR_ANY4, IP4_ADDR_ANY4, NULL, ethernetif_init, ethernet_input);
    netif_set_default(&netif);
    netif_set_link_down(&netif); // Until checkLink() sees one
    netif_set_up(&netif);

    if (usedSettings.useDHCP) {
        startDhcp();
    } else {
        useStaticAddress();
        setState(NetworkState_Ready);
    }
}

static void startCard(void) {
    switch (eth_start()) {
    case EthernetStart_Busy:
        break;
    case EthernetStart_Done:
        startInterface();
        break;
    case EthernetStart_InvalidMac:
        if (isPageOpen) {
            const uint8_t* mac = (const uint8_t*)forcedeth_hw_addr;

            printk("\n\nInvalid MAC address: %02X:%02X:%02X:%02X:%02X:%02X", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
        }
        // Fall through
    default:
        if (isPageOpen) {
            printk("\n\nStarting network interface failed.\nPress B or Back to return (keyboard: Esc).");
        }
        setState(NetworkState_CardFailed);
        break;
    }
}

// Tells lwIP when the cable is connected or disconnected. DHCP then asks for an address right away.
static void checkLink(void) {
    if (eth_has_link() == (netif_is_link_up(&netif) != 0)) {
        return;
    }
    if (eth_has_link() == false) {
        netif_set_link_down(&netif);
        return;
    }

    netif_set_link_up(&netif);
    restartDhcpTimeout();
    if (isDhcpMissing && currentNetworkState == NetworkState_Ready) { // Maybe it's another network
        startDhcp();
    }
}

static void waitForAddress(void) {
    const uint32_t elapsed = sys_now() - lastDhcpCheck;

    lastDhcpCheck += elapsed;
    if (elapsed > LONG_WORK_MS) {
        dhcpStartTime += elapsed; // Doesn't count
    }

    if (dhcp_supplied_address(&netif)) {
        setState(NetworkState_Ready);
    } else if (netif_is_link_up(&netif) && sys_now() - dhcpStartTime > DHCP_TIMEOUT_MS) {
        useStaticAddress();
        isDhcpMissing = true;
        setState(NetworkState_Ready);
    }
}

// The router can take the address back, or it's another one after the cable was connected again
static void checkAddress(void) {
    if (usedSettings.useDHCP && isDhcpMissing == false && dhcp_supplied_address(&netif) == false) {
        restartDhcpTimeout();
        setState(NetworkState_WaitingForAddress);
    }
}

// The network can come up while the page is open. Returns false if it's too early to say that there's no cable.
static bool checkMissingLink(void) {
    if (netif_is_link_up(&netif) || isLinkMissingShown) {
        return true;
    }
    if (sys_now() - pageStartTime < LINK_TIMEOUT_MS) {
        return false;
    }
    isLinkMissingShown = true;
    printk("\nNo link yet, is the cable connected? ");
    return true;
}

static void startWebServer(void) {
    printk("\n\nGo to 'http://%s' to flash your BIOS.\n", ip4addr_ntoa(&netif.ip_addr));
    httpd_init();
    printk("\n\nPress B or Back to quit net flash (keyboard: Esc).");
}

static void startServer(void) {
    if (isDhcpMissing || netif_is_link_up(&netif) == false) {
        printWarningMark();
    } else {
        printSuccessMark();
    }
    if (currentWebServerOp == WebServerOps_FTP) {
        startFtpServer();
    } else {
        startWebServer();
    }
    setState(NetworkState_ServerRunning);
}

static void closeListeners(void) {
    while (tcp_listen_pcbs.pcbs != NULL) {
        tcp_close(tcp_listen_pcbs.pcbs);
    }
}

// Nothing else frees them
static void dropConnections(void) {
    while (tcp_active_pcbs != NULL) {
        tcp_abort(tcp_active_pcbs);
    }
    while (tcp_tw_pcbs != NULL) {
        tcp_abort(tcp_tw_pcbs);
    }
}

static void startServerShutdown(void) {
    ftpServerStop();
    closeListeners();
    shutdownStartTime = sys_now();
    setState(NetworkState_ServerShuttingDown);
}

static void closePage(void) {
    isPageOpen   = false;
    netFlashOver = true;
    if (currentNetworkState == NetworkState_ServerRunning) {
        startServerShutdown();
    } else if (xblastSettings.OSsettings.enableNetwork == 0) {
        stopNetwork();
    }
}

static void updatePage(void) {
    if (isCancelPressed()) {
        currentWebServerOp = WebServerOps_NoOp; // Don't attempt to flash anything
        closePage();
    } else if (currentNetworkState == NetworkState_WaitingForAddress) {
        checkMissingLink();
    } else if (currentNetworkState == NetworkState_Ready) {
        if (checkMissingLink()) {
            startServer();
        }
    } else if (currentNetworkState == NetworkState_ServerRunning) {
        if (webUploadIsOver()) {
            closePage();
        } else if (currentWebServerOp == WebServerOps_FTP) {
            updateFtpServer();
        }
    }
}

static void shutDownServer(void) {
    if (tcp_active_pcbs != NULL && sys_now() - shutdownStartTime < SERVER_SHUTDOWN_TIMEOUT_MS) {
        return;
    }
    dropConnections();
    if (xblastSettings.OSsettings.enableNetwork) {
        setState(NetworkState_Ready);
    } else {
        stopNetwork();
    }
}

// One step. runBackgroundTasks() calls it all the time while the network is used.
void run_lwip(void) {
    // Flashing gets all the time. Only the browser still has to receive the end of the last page.
    if (currentNetworkState != NetworkState_ServerShuttingDown && Flash_getProgress().currentFlashOp != FlashOp_Idle) {
        return;
    }

    if (isCardUsed()) {
        ethernetif_input(&netif);
        checkLink();
    }

    if (currentNetworkState == NetworkState_CardStart) {
        startCard();
    } else if (currentNetworkState == NetworkState_WaitingForAddress) {
        waitForAddress();
    } else if (currentNetworkState == NetworkState_Ready) {
        checkAddress();
    } else if (currentNetworkState == NetworkState_ServerShuttingDown) {
        shutDownServer();
    }

    if (isPageOpen) {
        updatePage();
    }

    if (isCardUsed()) {
        sys_check_timeouts();
    }
}

// lwIP keeps these in the heap, which starts over when XBlast OS is restarted
static void freeTimersAndFragments(void) {
    struct sys_timeo** const first = sys_timeouts_get_next_timeout();

    for (int i = 0; i <= IP_REASS_MAXAGE; i++) { // They are all too old after this
        ip_reass_tmr();
    }
    while (*first != NULL) {
        sys_untimeout((*first)->h, (*first)->arg);
    }
}

void stopNetwork(void) {
    if (currentNetworkState == NetworkState_Idle) {
        return;
    }

    if (isCardUsed()) {
        ftpServerStop();
        closeListeners();
        dropConnections();
        dhcp_stop(&netif); // Tries to give the address back
        dhcp_cleanup(&netif);
        netif_remove(&netif);
        freeTimersAndFragments();
    }
    eth_stop();
    isPageOpen    = false;
    isDhcpMissing = false;
    setState(NetworkState_Idle);
}

static void startNetwork(void) {
    const AddressSettings settings = getAddressSettings();

    if (memcmp(&settings, &usedSettings, sizeof(settings)) != 0) {
        stopNetwork();
    }
    if (currentNetworkState == NetworkState_Idle) {
        usedSettings     = settings;
        networkStartTime = sys_now();
        setState(NetworkState_CardStart);
    }
}

void updateNetwork(void) {
    if (currentNetworkState == NetworkState_ServerShuttingDown) { // Not over yet
        return;
    }
    if (xblastSettings.OSsettings.enableNetwork) {
        startNetwork();
    } else {
        stopNetwork();
    }
}

const char* getNetworkStatus(void) {
    if (currentNetworkState == NetworkState_Idle) {
        return "";
    }
    if (currentNetworkState == NetworkState_CardFailed) {
        return "Network error";
    }
    if (isCardUsed() && netif_is_link_up(&netif) == false && sys_now() - networkStartTime >= LINK_TIMEOUT_MS) {
        return "No network cable";
    }
    if (currentNetworkState <= NetworkState_WaitingForAddress || netif_is_link_up(&netif) == false) {
        return "Connecting...";
    }
    return ip4addr_ntoa(&netif.ip_addr);
}

void startNetFlash(WebServerOps flashType) {
    if (currentNetworkState == NetworkState_ServerShuttingDown) { // The last page was left just now
        dropConnections();
        setState(NetworkState_Ready);
    } else if (currentNetworkState == NetworkState_CardFailed) { // Try again
        stopNetwork();
    }
    startNetwork();

    currentWebServerOp = flashType;
    postProcessBuf     = NULL;
    postProcessBufSize = 0;
    netFlashOver       = false;
    webUploadReset();

    isPageOpen         = true;
    isLinkMissingShown = false;
    pageStartTime      = sys_now();
    printk("\n\nPress B or Back to cancel (keyboard: Esc).\nAcquiring IP address. ");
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
        UserBanks_setNextName(NULL);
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
