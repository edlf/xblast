// SPDX-License-Identifier: GPL-2.0-or-later

// The network with the real lwIP, on a network card that's connected to a router with a DHCP server.

#include "drivers/usb/sys/xpad.h"
#include "fakes.h"
#include "lwip/inet_chksum.h"
#include "tests.h"

static bool isQuitPressed;

// The makefile hides everything defined here from the other tests
#define isCancelPressed() isQuitPressed
#include "lwip-2.2.1/ethernetif.c"
#include "xblast/network/WebServerOps.c"

#define DHCP_OFFSET 28 // After the IP and UDP headers
#define DHCP_SIZE   300
#define OPTIONS     (DHCP_OFFSET + 240)
#define DHCP_COOKIE "\x63\x82\x53\x63"

enum { DISCOVER = 1,
       OFFER    = 2,
       REQUEST  = 3,
       DECLINE  = 4,
       ACK      = 5 };

char           forcedeth_hw_addr[6] = {0x00, 0x50, 0xF2, 0x12, 0x34, 0x57};

static uint8_t answer[14 + DHCP_OFFSET + DHCP_SIZE]; // From the router
static bool    isAnswerWaiting;
static int     answerLength;
static bool    isConnected, hasServer, isStarted;
static bool    isTaken; // Another device has the address that the router gives
static int     discoverCount, requestCount, declineCount;

EthernetStart  eth_start(void) {
    isStarted = true;
    return EthernetStart_Done;
}

void eth_stop(void) {
    isStarted = false;
}

bool eth_has_link(void) {
    return isConnected;
}

int eth_poll_into(char* buffer, int* length) {
    if (isAnswerWaiting == false) {
        return 0;
    }
    isAnswerWaiting = false;
    memcpy(buffer, answer, sizeof(answer));
    *length = answerLength;
    return 1;
}

static void answerWith(const uint8_t* request, uint8_t type) {
    static const uint8_t options[] = {53, 1, 0, 54, 4, 10, 0, 0, 1, 51, 4, 0, 0, 0x0E, 0x10, 1, 4, 255, 255, 255, 0, 3, 4, 10, 0, 0, 1, 255};
    uint8_t*             ip        = &answer[14];
    uint8_t*             dhcp      = &ip[DHCP_OFFSET];
    uint16_t             checksum;

    memset(answer, 0, sizeof(answer));
    memcpy(answer, forcedeth_hw_addr, 6);
    memcpy(&answer[6], "\x02\x00\x00\x00\x00\x01\x08\x00", 8);
    memcpy(ip, "\x45\x00\x01\x48\x00\x00\x00\x00\x40\x11\x00\x00\x0A\x00\x00\x01\xFF\xFF\xFF\xFF", 20);
    checksum = inet_chksum(ip, 20);
    memcpy(&ip[10], &checksum, 2);
    memcpy(&ip[20], "\x00\x43\x00\x44\x01\x34\x00\x00", 8); // From port 67 to port 68

    dhcp[0] = 2;
    dhcp[1] = 1;
    dhcp[2] = 6;
    memcpy(&dhcp[4], &request[DHCP_OFFSET + 4], 4);    // Transaction
    memcpy(&dhcp[16], "\x0A\x00\x00\x07", 4);          // For the console
    memcpy(&dhcp[28], &request[DHCP_OFFSET + 28], 16); // MAC address
    memcpy(&dhcp[236], DHCP_COOKIE, 4);
    memcpy(&dhcp[240], options, sizeof(options));
    dhcp[242]       = type;
    isAnswerWaiting = true;
    answerLength    = sizeof(answer);
}

// The MAC address of the router, or of the other device with the same address. Requests to the router aren't sent before this.
static void answerArp(const uint8_t* request) {
    static const uint8_t router[] = {2, 0, 0, 0, 0, 1, 10, 0, 0, 1};
    static const uint8_t other[]  = {2, 0, 0, 0, 0, 2, 10, 0, 0, 7};
    const uint8_t*       device   = isTaken && memcmp(&request[24], &other[6], 4) == 0 ? other : router;

    if (memcmp(&request[24], &device[6], 4) != 0) {
        return;
    }
    memcpy(answer, forcedeth_hw_addr, 6);
    memcpy(&answer[6], "\x02\x00\x00\x00\x00\x01\x08\x06\x00\x01\x08\x00\x06\x04\x00\x02", 16);
    memcpy(&answer[22], device, sizeof(router));
    memcpy(&answer[32], &request[8], 10);
    isAnswerWaiting = true;
    answerLength    = 60;
}

void eth_transmit(const char* destination, uint32_t type, uint32_t size, const void* data) {
    const uint8_t* packet = data;

    CHECK(isStarted);
    if (isConnected && type == 0x806) {
        answerArp(packet);
    }
    if (isConnected == false || type != 0x800 || packet[9] != 17 || memcmp(&packet[OPTIONS - 4], DHCP_COOKIE, 4) != 0) {
        return;
    }
    CHECK(packet[OPTIONS] == 53); // Always the first one
    switch (packet[OPTIONS + 2]) {
    case DISCOVER:
        discoverCount++;
        if (hasServer) {
            answerWith(packet, OFFER);
        }
        break;
    case REQUEST:
        requestCount++;
        if (hasServer) {
            answerWith(packet, ACK);
        }
        break;
    case DECLINE:
        declineCount++;
        break;
    }
}

void httpd_init(void) {
    struct tcp_pcb* pcb = tcp_new();

    CHECK(tcp_bind(pcb, IP4_ADDR_ANY, 80) == ERR_OK); // Not in use anymore
    CHECK(tcp_listen(pcb) != NULL);
}

static void runFor(uint32_t seconds) {
    for (uint32_t i = 0; i < seconds * 100; i++) {
        currentTime += 10;
        run_lwip();
    }
}

static bool hasAddress(void) {
    return currentNetworkState == NetworkState_Ready && strcmp(ip4addr_ntoa(&netif.ip_addr), "10.0.0.7") == 0;
}

static bool hasNoAddress(void) {
    return currentNetworkState == NetworkState_WaitingForAddress && ip4_addr_isany_val(netif.ip_addr);
}

// lwIP can't use anything of the heap afterwards, it starts over with "Restart XBlast OS"
static bool isAllFreed(void) {
    return *sys_timeouts_get_next_timeout() == NULL && netif_list == NULL && netif_default == NULL && udp_pcbs == NULL && tcp_listen_pcbs.pcbs == NULL &&
           tcp_active_pcbs == NULL && tcp_tw_pcbs == NULL && tcp_bound_pcbs == NULL && netif_dhcp_data(&netif) == NULL;
}

static void begin(bool isCableConnected, bool isServerOn) {
    stopNetwork();
    resetXbox(NO_MODCHIP, false);
    xblastSettings.OSsettings.enableNetwork = 1;
    xblastSettings.OSsettings.useDHCP       = 1;
    memcpy(xblastSettings.OSsettings.staticIP, "\xC0\xA8\x01\x22", 4);
    isConnected     = isCableConnected;
    hasServer       = isServerOn;
    isTaken         = false;
    isAnswerWaiting = false;
    isQuitPressed   = false;
    discoverCount   = 0;
    requestCount    = 0;
    declineCount    = 0;
    clearScreen();
    updateNetwork();
}

static void testDhcp(void) {
    startTest("Network: address from the router, several times");
    for (int i = 0; i < 3; i++) {
        begin(true, true);
        runFor(15);
        CHECK(hasAddress() && discoverCount == 1 && screen[0] == '\0');
        runFor(3 * 3600); // It has to be renewed
        CHECK(hasAddress() && discoverCount == 1 && requestCount >= 6);
        stopNetwork();
        CHECK(isAllFreed() && isStarted == false);
    }

    // While it still waits
    begin(true, false);
    runFor(5);
    stopNetwork();
    CHECK(isAllFreed());
}

static void testLateCable(void) {
    startTest("Network: address with a cable that is connected later");
    begin(false, true);
    runFor(600);
    CHECK(currentNetworkState == NetworkState_WaitingForAddress && discoverCount == 0);
    isConnected = true;
    runFor(15);
    CHECK(hasAddress());

    // The same address after a short interruption
    isConnected = false;
    runFor(10);
    isConnected = true;
    runFor(15);
    CHECK(hasAddress());

    // To a network that doesn't have the address anymore
    hasServer   = false;
    isConnected = false;
    runFor(1);
    isConnected = true;
    runFor(1);
    CHECK(hasNoAddress());
    runFor(600);
    CHECK(hasNoAddress());
    stopNetwork();
    CHECK(isAllFreed());
}

static void testNoServer(void) {
    startTest("Network: the router doesn't answer");
    begin(true, false);
    runFor(14);
    CHECK(hasNoAddress() && strcmp(getNetworkStatus(), "Connecting...") == 0);
    runFor(2);
    CHECK(hasNoAddress() && strcmp(getNetworkStatus(), "No IP address") == 0);
    runFor(3600);
    CHECK(hasNoAddress() && discoverCount > 50);
    hasServer = true; // Asked at least once a minute
    runFor(65);
    CHECK(hasAddress() && strcmp(getNetworkStatus(), "10.0.0.7") == 0);
    stopNetwork();
    CHECK(isAllFreed());
}

static void testConflict(void) {
    startTest("Network: check for IP conflicts");
    begin(true, true);
    runFor(2);
    CHECK(hasAddress()); // Not checked
    runFor(60);
    CHECK(hasAddress() && declineCount == 0);
    begin(true, true);
    isTaken = true;
    runFor(60);
    CHECK(hasAddress() && declineCount == 0);

    begin(true, true);
    xblastSettings.OSsettings.checkIPConflict = 1;
    runFor(3);
    CHECK(hasNoAddress());
    runFor(12);
    CHECK(hasAddress() && declineCount == 0);

    // Used by another device, until that one is turned off
    begin(true, true);
    xblastSettings.OSsettings.checkIPConflict = 1;
    isTaken                                   = true;
    for (int i = 0; i < 60; i++) {
        runFor(1);
        CHECK(hasNoAddress());
    }
    CHECK(declineCount >= 2);
    isTaken = false;
    runFor(30);
    CHECK(hasAddress());

    // Turned off while it checks
    begin(true, true);
    xblastSettings.OSsettings.checkIPConflict = 1;
    runFor(3);
    CHECK(hasNoAddress());
    xblastSettings.OSsettings.checkIPConflict = 0;
    runFor(1);
    CHECK(hasAddress());
    stopNetwork();
    CHECK(isAllFreed());
}

// Unlocking a drive can take minutes, and nothing else runs meanwhile
static void testLongWork(void) {
    startTest("Network: long work while it waits for an address");
    for (int start = 0; start < 24; start++) {
        begin(true, true);
        xblastSettings.OSsettings.checkIPConflict = start & 1;
        runFor(start / 2);
        currentTime += 5 * 60 * 1000;
        runFor(20);
        CHECK(hasAddress());
    }
    stopNetwork();
    CHECK(isAllFreed());
}

static void testPages(void) {
    startTest("Network: net flash is opened again and again");
    begin(true, true);
    runFor(15);
    for (int i = 0; i < 5; i++) {
        clearScreen();
        startNetFlash(WebServerOps_BIOSFlash);
        run_lwip();
        CHECK(contains(screen, "http://10.0.0.7'") && tcp_listen_pcbs.pcbs != NULL);
        isQuitPressed = true;
        run_lwip();
        isQuitPressed = false;
        CHECK(netflashPostProcess() && tcp_listen_pcbs.pcbs == NULL);
        runFor(1);
        CHECK(hasAddress());
    }
    startNetFlash(WebServerOps_BIOSFlash);
    run_lwip();
    stopNetwork();
    CHECK(isAllFreed());
}

void testAddress(void) {
    netif_list    = NULL; // The one of the FTP test
    netif_default = NULL;

    testDhcp();
    testLateCable();
    testNoServer();
    testConflict();
    testLongWork();
    testPages();
}
