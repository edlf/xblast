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
#include "lwip/priv/tcp_priv.h"
#include "lwip/sys.h"
#include "lwip/timeouts.h"
#include "string.h"
#include "tests.h"
#include <stdio.h>

static char           events[1000]; // What it did, "word;" for each one
static uint32_t       now;          // In ms
static bool           isQuitPressed, isAddressGiven, isUploadOver, isFlashing;
static int            ftpClients;
static struct tcp_pcb connection;

static void           add(const char* event) {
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
#define risefall_xpad_BUTTON(button)             (isQuitPressed ? 1 : 0)
#define risefall_xpad_STATE(state)               0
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
#define httpd_init()                             add("http")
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
#define LockHDD(drive, verbose, source)          changeLock("lock", drive, source)
#define UnlockHDD(drive, verbose, source)        changeLock("unlock", drive, source)
#include "xblast/network/WebServerOps.c"

static void start(WebServerOps operation, bool useDHCP) {
    resetXbox(NO_MODCHIP, false);
    LPCmodSettings.OSsettings.useDHCP = useDHCP;
    memcpy(LPCmodSettings.OSsettings.staticIP, "\xC0\xA8\x01\x22", 4);
    isQuitPressed  = false;
    isAddressGiven = false;
    isFlashing     = false;
    ftpClients     = 0;
    events[0]      = '\0';
    startNetFlash(operation);
    CHECK(currentNetworkState == NetworkState_Init && netflashPostProcess() == false);
    run_lwip();
}

static void run(int count) {
    for (int i = 0; i < count; i++) {
        run_lwip();
    }
}

static void testStart(void) {
    startTest("Net flash: address and start");
    start(WebServerOps_BIOSFlash, false);
    CHECK(happened("lwip;release;inform;") && netif_default == &netif && netif_list == &netif);
    run(5);
    CHECK(happened("http;") && contains(screen, "http://192.168.1.34'") && currentNetworkState == NetworkState_ServerRunning);

    start(WebServerOps_BIOSFlash, true); // Without stopping the last one
    CHECK(happened("release;lwip;dhcp;"));
    run(5);
    CHECK(happened("") && currentNetworkState == NetworkState_DHCPStart);
    clearScreen();
    isAddressGiven = true;
    run(5);
    CHECK(happened("http;") && contains(screen, "http://10.0.0.7'"));

    // No answer
    start(WebServerOps_BIOSFlash, true);
    events[0] = '\0';
    clearScreen();
    now += DHCP_TIMEOUT_MS;
    run(5);
    CHECK(happened(""));
    now++;
    run(5);
    CHECK(happened("release;inform;http;") && contains(screen, "http://192.168.1.34'"));
    stopNetwork();
    CHECK(happened("release;stopped;") && currentNetworkState == NetworkState_Idle);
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
        CHECK(netflashPostProcess() && happened("")); // The file isn't used
        run(1);
        CHECK(happened("release;stopped;") && currentNetworkState == NetworkState_Cleanup);
        run(2);
        CHECK(currentNetworkState == NetworkState_Idle);
    }
}

static void testUploadedFiles(void) {
    static const struct {
        WebServerOps operation;
        bool         isLocked;
        const char*  event;
    } uploads[] = {
        {  WebServerOps_BIOSFlash, false,   "bios 9,4;"},
        {WebServerOps_EEPROMFlash, false, "eeprom 9,4;"},
        {   WebServerOps_HDD0Lock, false,   "lock 0,9;"},
        {   WebServerOps_HDD1Lock,  true, "unlock 1,9;"},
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
    isFlashing      = true;
    run(5);
    now += SERVER_SHUTDOWN_TIMEOUT_MS - 1;
    run(5);
    CHECK(happened("") && currentNetworkState == NetworkState_ServerShuttingDown);
    now++;
    run(5);
    CHECK(happened("dropped;release;stopped;") && currentNetworkState == NetworkState_Cleanup);
    isFlashing = false;
    run(1);
    CHECK(currentNetworkState == NetworkState_Idle);
}

static void testFtpMode(void) {
    startTest("Net flash: FTP server");
    start(WebServerOps_FTP, false);
    run(2);
    CHECK(happened("lwip;release;inform;ftp;") && contains(screen, "ftp://192.168.1.34'") && contains(screen, "Connections: 0"));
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
    testStart();
    testQuit();
    testUploadedFiles();
    testShutdown();
    testFtpMode();

    driveInfo[1].securityState = 0;
    netif_list                 = NULL;
    netif_default              = NULL;
}
