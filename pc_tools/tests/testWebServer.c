// SPDX-License-Identifier: GPL-2.0-or-later

#include "BootIde.h"
#include "EepromEditMenuActions.h"
#include "FlashDriver.h"
#include "FlashUi.h"
#include "FtpServer.h"
#include "HDDLockMenuActions.h"
#include "WebUpload.h"
#include "drivers/ethernet/forcedeth.h"
#include "drivers/usb/sys/xpad.h"
#include "ethernetif.h"
#include "fakes.h"
#include "httpd.h"
#include "lwip/dhcp.h"
#include "lwip/init.h"
#include "lwip/ip4_frag.h"
#include "lwip/priv/tcp_priv.h"
#include "lwip/sys.h"
#include "lwip/timeouts.h"
#include "string.h"
#include "tests.h"
#include <stdio.h>

static char              events[1000]; // What it did, "word;" for each one
static uint32_t          now;          // In ms
static bool              isQuitPressed, isAddressGiven, isUploadOver, isFlashing, hasLink;
static EthernetStart     cardResult;
static int               ftpClients;
static struct tcp_pcb    connection, listener;
static struct sys_timeo* noTimers;

static void              add(const char* event) {
    sprintf(&events[strlen(events)], "%s;", event);
}

static bool happened(const char* expected) {
    const bool result = strcmp(events, expected) == 0;

    if (result == false) {
        print("  \"%s\" instead of \"%s\"\n", events, expected);
    }
    events[0] = '\0';
    return result;
}

static bool isAnswered(struct netif* card) {
    if (isAddressGiven) {
        IP4_ADDR(&card->ip_addr, 10, 0, 0, 7);
    }
    return isAddressGiven;
}

static void dropConnection(struct tcp_pcb* pcb) {
    CHECK(pcb == &connection);
    tcp_active_pcbs = NULL;
    add("dropped");
}

static void stopListening(struct tcp_pcb* pcb) {
    CHECK(pcb == &listener);
    tcp_listen_pcbs.pcbs = NULL;
    add("closed");
}

static void startHttp(void) {
    CHECK(tcp_listen_pcbs.pcbs == NULL); // The port would be in use
    tcp_listen_pcbs.pcbs = &listener;
    add("http");
}

static err_t initCard(struct netif* card) {
    return ERR_OK;
}

static bool startFtp(void) {
    add("ftp");
    return true;
}

static FlashProgress getProgress(void) {
    FlashProgress progress  = {0};

    progress.currentFlashOp = isFlashing ? FlashOp_EraseInProgress : FlashOp_Idle;
    return progress;
}

static void useFile(const char* name, const uint8_t* data, uint32_t size) {
    char text[50];

    sprintf(text, "%s %u,%u", name, data[0], size);
    add(text);
}

static void changeLock(const char* name, int drive, const EEPROMDATA* source) {
    char text[50];

    sprintf(text, "%s %d,%u", name, drive, *(const uint8_t*)source);
    add(text);
}

// The makefile hides everything defined here from the other tests
#define currentWebServerOp                       testedOperation
#define isCancelPressed()                        isQuitPressed
#define sys_now()                                now
#define sys_check_timeouts()                     ((void)0)
#define lwip_init()                              add("lwip")
#define dhcp_start(card)                         add("dhcp")
#define dhcp_stop(card)                          add("release")
#define dhcp_inform(card)                        add("inform")
#define dhcp_supplied_address(card)              isAnswered(card)
#define ethernetif_init                          initCard
#define ethernetif_input(card)                   ((void)0)
#define eth_stop()                               add("stopped")
#define httpd_init()                             startHttp()
#define eth_start()                              cardResult
#define eth_has_link()                           hasLink
#define dhcp_cleanup(card)                       ((void)0)
#define tcp_close(pcb)                           stopListening(pcb)
#define sys_timeouts_get_next_timeout()          (&noTimers)
#define ip_reass_tmr()                           ((void)0)
#define tcp_abort(pcb)                           dropConnection(pcb)
#define webUploadReset()                         (isUploadOver = false)
#define webUploadIsOver()                        isUploadOver
#define ftpServerStart()                         startFtp()
#define ftpServerStop()                          ((void)0)
#define ftpServerPoll()                          ((void)0)
#define ftpServerGetConnections()                ftpClients
#define Flash_getProgress()                      getProgress()
#define FlashFileFromBuffer(data, size, confirm) useFile("bios", data, size)
#define loadEEPROMImage(data, size, verbose)     useFile("eeprom", data, size)
#define LockHDD(drive, isInteractive, source)    changeLock("lock", drive, source)
#define UnlockHDD(drive, isInteractive, source)  changeLock("unlock", drive, source)
#include "xblast/network/WebServerOps.c"

static void run(int count) {
    for (int i = 0; i < count; i++) {
        run_lwip();
    }
}

// Like the menus do, without long work in between
static void runFor(uint32_t ms) {
    for (uint32_t i = 0; i < ms; i += 500) {
        now += 500;
        run(1);
    }
}

// Nothing is open yet
static void reset(bool isEnabled, bool useDHCP) {
    stopNetwork();
    resetXbox(NO_MODCHIP, false);
    xblastSettings.OSsettings.enableNetwork = isEnabled;
    xblastSettings.OSsettings.useDHCP       = useDHCP;
    memcpy(xblastSettings.OSsettings.staticIP, "\xC0\xA8\x01\x22", 4);
    isQuitPressed  = false;
    isAddressGiven = false;
    isFlashing     = false;
    hasLink        = true;
    cardResult     = EthernetStart_Done;
    ftpClients     = 0;
    events[0]      = '\0';
    clearScreen();
}

static void start(WebServerOps operation, bool useDHCP) {
    reset(false, useDHCP);
    startNetFlash(operation);
    CHECK(currentNetworkState == NetworkState_CardStart && netflashPostProcess() == false);
}

static void testStart(void) {
    startTest("Net flash: address and start");
    start(WebServerOps_BIOSFlash, false);
    cardResult = EthernetStart_Busy;
    run(5);
    CHECK(happened("") && currentNetworkState == NetworkState_CardStart);
    cardResult = EthernetStart_Done;
    run(1);
    CHECK(netif_default == &netif && netif_list == &netif);
    run(5);
    CHECK(happened("lwip;inform;http;") && contains(screen, "http://192.168.1.34'") && currentNetworkState == NetworkState_ServerRunning);

    start(WebServerOps_BIOSFlash, true);
    run(5);
    CHECK(happened("lwip;dhcp;") && currentNetworkState == NetworkState_WaitingForAddress);
    isAddressGiven = true;
    run(5);
    CHECK(happened("http;") && contains(screen, "http://10.0.0.7'"));

    // No answer
    start(WebServerOps_BIOSFlash, true);
    run(2);
    events[0] = '\0';
    now += ADDRESS_TIMEOUT_MS - 1;
    run(5);
    CHECK(contains(screen, "No IP address") == false);
    now++;
    run(5);
    CHECK(contains(screen, "No IP address"));
    clearScreen();
    runFor(ADDRESS_TIMEOUT_MS * 20);
    CHECK(happened("") && screen[0] == '\0' && currentNetworkState == NetworkState_WaitingForAddress); // Only shown once
    isAddressGiven = true;
    run(5);
    CHECK(happened("http;") && contains(screen, "http://10.0.0.7'"));
    stopNetwork();
    CHECK(happened("closed;release;stopped;") && currentNetworkState == NetworkState_Idle && netif_list == NULL);
    stopNetwork();
    CHECK(happened(""));
}

static void testNoCard(void) {
    startTest("Net flash: no network card");
    for (int isEnabled = 0; isEnabled < 2; isEnabled++) {
        reset(isEnabled, true);
        cardResult = EthernetStart_NoCard;
        startNetFlash(WebServerOps_FTP);
        run(5);
        CHECK(contains(screen, "failed") && netflashPostProcess() == false && currentNetworkState == NetworkState_CardFailed);
        isQuitPressed = true;
        run(1);
        CHECK(netflashPostProcess() && currentNetworkState == (isEnabled ? NetworkState_CardFailed : NetworkState_Idle));
        CHECK(happened(isEnabled ? "" : "stopped;"));
    }

    // Only tried again when a page needs it
    isQuitPressed = false;
    updateNetwork();
    CHECK(currentNetworkState == NetworkState_CardFailed);
    cardResult = EthernetStart_Done;
    startNetFlash(WebServerOps_FTP);
    run(5);
    CHECK(happened("stopped;lwip;dhcp;"));
}

static void testNoCable(void) {
    startTest("Net flash: no cable");
    for (int useDHCP = 0; useDHCP < 2; useDHCP++) {
        reset(true, useDHCP);
        hasLink = false;
        startNetFlash(WebServerOps_BIOSFlash);
        run(5);
        now += LINK_TIMEOUT_MS - 1;
        run(5);
        CHECK(contains(screen, "cable") == false && contains(screen, "http:") == false);
        now++;
        run(5);
        CHECK(contains(screen, "cable") && contains(screen, "http:") == (useDHCP == 0));
        clearScreen();
        runFor(ADDRESS_TIMEOUT_MS * 2);
        CHECK(contains(screen, "cable") == false && contains(screen, "No IP address") == false); // Only once
        CHECK(currentNetworkState == (useDHCP ? NetworkState_WaitingForAddress : NetworkState_ServerRunning));
    }

    // Connected later. The router has the whole time to answer.
    hasLink = true;
    run(1);
    now += ADDRESS_TIMEOUT_MS - 1;
    run(1);
    CHECK(currentNetworkState == NetworkState_WaitingForAddress && contains(screen, "No IP address") == false);
    isAddressGiven = true;
    run(5);
    CHECK(contains(screen, "http://10.0.0.7'"));
}

static void testBackground(void) {
    startTest("Network: in the background");
    reset(true, true);
    isQuitPressed = true; // Belongs to the menus
    updateNetwork();
    run(5);
    isAddressGiven = true;
    run(5);
    updateNetwork();
    run(5);
    CHECK(happened("lwip;dhcp;") && currentNetworkState == NetworkState_Ready && screen[0] == '\0');
    isQuitPressed = false;

    // The address stays when a page is closed
    for (int i = 0; i < 3; i++) {
        startNetFlash(i == 1 ? WebServerOps_FTP : WebServerOps_BIOSFlash);
        run(2);
        CHECK(happened(i == 1 ? "ftp;" : "http;") && contains(screen, "10.0.0.7'"));
        isQuitPressed = true;
        run(1);
        CHECK(netflashPostProcess());
        isQuitPressed = false;
        updateNetwork();
        run(2);
        CHECK(happened(i == 1 ? "" : "closed;") && currentNetworkState == NetworkState_Ready);
        clearScreen();
    }

    // Opened again before the last connection is closed
    startNetFlash(WebServerOps_BIOSFlash);
    run(1);
    connection.next = NULL;
    tcp_active_pcbs = &connection;
    isQuitPressed   = true;
    run(3);
    isQuitPressed = false;
    CHECK(happened("http;closed;") && currentNetworkState == NetworkState_ServerShuttingDown);
    startNetFlash(WebServerOps_BIOSFlash);
    run(1);
    CHECK(happened("dropped;http;") && currentNetworkState == NetworkState_ServerRunning);
    isQuitPressed = true;
    run(3);
    isQuitPressed = false;
    CHECK(happened("closed;"));

    // Flashing gets all the time
    isFlashing = true;
    startNetFlash(WebServerOps_BIOSFlash);
    run(5);
    CHECK(happened("") && currentNetworkState == NetworkState_Ready);
    isFlashing = false;
    run(1);
    CHECK(happened("http;"));
}

static void testSettingsChange(void) {
    startTest("Network: settings that change");
    reset(true, false);
    updateNetwork();
    run(3);
    CHECK(happened("lwip;inform;") && currentNetworkState == NetworkState_Ready);
    xblastSettings.OSsettings.staticIP[3] = 9;
    updateNetwork();
    CHECK(happened("release;stopped;") && currentNetworkState == NetworkState_CardStart);
    run(3);
    CHECK(happened("lwip;inform;") && ip4_addr4(&netif.ip_addr) == 9);
    xblastSettings.OSsettings.useDHCP = 1;
    startNetFlash(WebServerOps_BIOSFlash); // From the same menu
    run(3);
    CHECK(happened("release;stopped;lwip;dhcp;"));
    isQuitPressed = true;
    run(1);
    isQuitPressed                           = false;
    xblastSettings.OSsettings.enableNetwork = 0;
    updateNetwork();
    CHECK(happened("release;stopped;") && currentNetworkState == NetworkState_Idle);
    updateNetwork();
    run(3);
    CHECK(happened("") && currentNetworkState == NetworkState_Idle);
}

static void testStatus(void) {
    startTest("Network: status in the main menu");
    reset(true, true);
    CHECK(strcmp(getNetworkStatus(), "") == 0);
    hasLink = false;
    updateNetwork();
    CHECK(strcmp(getNetworkStatus(), "Connecting...") == 0);
    run(3);
    CHECK(strcmp(getNetworkStatus(), "Connecting...") == 0); // Too early to tell
    now += LINK_TIMEOUT_MS;
    CHECK(strcmp(getNetworkStatus(), "No network cable") == 0);
    hasLink = true;
    run(3);
    CHECK(strcmp(getNetworkStatus(), "Connecting...") == 0);
    now += ADDRESS_TIMEOUT_MS;
    CHECK(strcmp(getNetworkStatus(), "No IP address") == 0);
    isAddressGiven = true;
    run(3);
    CHECK(strcmp(getNetworkStatus(), "10.0.0.7") == 0);
    hasLink = false;
    run(3);
    CHECK(strcmp(getNetworkStatus(), "No network cable") == 0);

    reset(true, true);
    cardResult = EthernetStart_NoCard;
    updateNetwork();
    run(1);
    CHECK(strcmp(getNetworkStatus(), "Network error") == 0);
}

static void testQuit(void) {
    const uint8_t data[4] = {9};

    startTest("Net flash: cancelled");
    for (int isRunning = 0; isRunning < 2; isRunning++) {
        start(WebServerOps_BIOSFlash, true);
        isAddressGiven = isRunning;
        run(3);
        CHECK(newPostProcessData(data, sizeof(data)));
        events[0]     = '\0';
        isQuitPressed = true;
        run(1);
        CHECK(netflashPostProcess() && happened(isRunning ? "closed;" : "release;stopped;")); // The file isn't used
        run(1);
        CHECK(happened(isRunning ? "release;stopped;" : "") && currentNetworkState == NetworkState_Idle);
    }
}

static void testUploadedFiles(void) {
    static const struct {
        WebServerOps operation;
        bool         isLocked;
        const char*  event;
    } uploads[] = {
        {  WebServerOps_BIOSFlash, false,   "closed;bios 9,4;"},
        {WebServerOps_EEPROMFlash, false, "closed;eeprom 9,4;"},
        {   WebServerOps_HDD0Lock, false,   "closed;lock 0,9;"},
        {   WebServerOps_HDD1Lock,  true, "closed;unlock 1,9;"},
    };
    const uint8_t data[4] = {9};

    startTest("Net flash: uploaded files");
    for (int i = 0; i < sizeof(uploads) / sizeof(uploads[0]); i++) {
        start(uploads[i].operation, false);
        driveInfo[1].securityState = uploads[i].isLocked ? DRIVE_SECURITY_ENABLED : 0;
        run(3);
        CHECK(newPostProcessData(data, sizeof(data)) && newPostProcessData(data, sizeof(data)) == false);
        CHECK(netflashPostProcess() == false); // The browser doesn't have the last page yet
        events[0]    = '\0';
        isUploadOver = true;
        run(1);
        CHECK(netflashPostProcess() && happened(uploads[i].event));
        CHECK(postProcessBuf == NULL);
        run(3);
        CHECK(currentNetworkState == NetworkState_Idle);
    }
}

static void testShutdown(void) {
    startTest("Net flash: open connections and the flash");
    start(WebServerOps_BIOSFlash, false);
    run(3);
    events[0]       = '\0';
    connection.next = NULL;
    tcp_active_pcbs = &connection;
    isUploadOver    = true;
    run(1);
    isFlashing = true; // The browser still gets the last page
    run(5);
    now += SERVER_SHUTDOWN_TIMEOUT_MS - 1;
    run(5);
    CHECK(happened("closed;") && currentNetworkState == NetworkState_ServerShuttingDown);
    now++;
    run(5);
    CHECK(happened("dropped;release;stopped;") && currentNetworkState == NetworkState_Idle);
}

static void testFtpMode(void) {
    startTest("Net flash: FTP server");
    start(WebServerOps_FTP, false);
    run(3);
    CHECK(happened("lwip;inform;ftp;") && contains(screen, "ftp://192.168.1.34'") && contains(screen, "Connections: 0"));
    clearScreen();
    run(3);
    CHECK(contains(screen, "Connections") == false); // Only when it changes
    ftpClients = 2;
    run(3);
    CHECK(contains(screen, "Connections: 2"));
    isQuitPressed = true;
    run(5);
    CHECK(happened("release;stopped;") && currentNetworkState == NetworkState_Idle);
}

void testWebServer(void) {
    netif_list    = NULL; // The one of the FTP test
    netif_default = NULL;

    testStart();
    testNoCard();
    testNoCable();
    testBackground();
    testSettingsChange();
    testStatus();
    testQuit();
    testUploadedFiles();
    testShutdown();
    testFtpMode();
    stopNetwork();
    driveInfo[1].securityState = 0;
}
