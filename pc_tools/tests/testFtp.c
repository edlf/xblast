// SPDX-License-Identifier: GPL-2.0-or-later

// The FTP server, with the real lwIP. The clients are in the same lwIP: what it sends comes back to it.

#include "BootIde.h"
#include "FtpServer.h"
#include "fakes.h"
#include "lwip/init.h"
#include "lwip/ip4.h"
#include "lwip/priv/tcp_priv.h"
#include "lwip/tcp.h"
#include "lwip/timeouts.h"
#include "sortHelpers.h"
#include "string.h"
#include "tests.h"
#include <stdio.h>
#include <stdlib.h>

#define MAX_PACKETS 1000
#define DATA_SIZE   300000

typedef struct {
    struct tcp_pcb *control, *data;
    char            replies[2048];
    uint32_t        repliesLength;
    bool            isClosed; // By the server

    uint8_t         received[DATA_SIZE];
    uint32_t        receivedLength;
    bool            isDataClosed, isDataLost;
    const uint8_t*  toSend;
    uint32_t        sendLeft;
} Client;

static Client       clients[FTP_MAX_SESSIONS + 1];
static uint8_t      content[4][DATA_SIZE];
static uint32_t     currentTime;
static int          lostPackets; // One of that many is lost, 0 for none

static struct netif card;
static struct pbuf* packets[MAX_PACKETS];
static int          packetCount, sentCount;

uint32_t            sys_now(void) {
    return currentTime;
}

static err_t sendPacket(struct netif* netif, struct pbuf* p, const ip4_addr_t* address) {
    CHECK(packetCount < MAX_PACKETS);
    sentCount++;
    if (lostPackets != 0 && sentCount % lostPackets == 0) {
        return ERR_OK;
    }
    packets[packetCount++] = pbuf_clone(PBUF_LINK, PBUF_RAM, p);
    return ERR_OK;
}

static err_t initCard(struct netif* netif) {
    netif->output = sendPacket;
    netif->mtu    = 1500;
    netif->flags  = NETIF_FLAG_LINK_UP;
    return ERR_OK;
}

// Client

static err_t onReplies(void* arg, struct tcp_pcb* pcb, struct pbuf* p, err_t error) {
    Client* client = arg;

    if (p == NULL) {
        client->isClosed = true;
        return ERR_OK;
    }
    CHECK(client->repliesLength + p->tot_len < sizeof(client->replies));
    pbuf_copy_partial(p, &client->replies[client->repliesLength], p->tot_len, 0);
    client->repliesLength += p->tot_len;
    client->replies[client->repliesLength] = '\0';
    tcp_recved(pcb, p->tot_len);
    pbuf_free(p);
    return ERR_OK;
}

static void onControlLost(void* arg, err_t error) {
    ((Client*)arg)->control  = NULL;
    ((Client*)arg)->isClosed = true;
}

static err_t onData(void* arg, struct tcp_pcb* pcb, struct pbuf* p, err_t error) {
    Client* client = arg;

    if (p == NULL) {
        client->isDataClosed = true;
        return ERR_OK;
    }
    CHECK(client->receivedLength + p->tot_len <= DATA_SIZE);
    pbuf_copy_partial(p, &client->received[client->receivedLength], p->tot_len, 0);
    client->receivedLength += p->tot_len;
    tcp_recved(pcb, p->tot_len);
    pbuf_free(p);
    return ERR_OK;
}

static void onDataLost(void* arg, err_t error) {
    ((Client*)arg)->data       = NULL;
    ((Client*)arg)->isDataLost = true;
}

static void closeClientConnection(struct tcp_pcb** pcb) {
    if (*pcb != NULL) {
        tcp_arg(*pcb, NULL);
        tcp_recv(*pcb, NULL);
        tcp_err(*pcb, NULL);
        CHECK(tcp_close(*pcb) == ERR_OK);
        *pcb = NULL;
    }
}

static void sendMore(Client* client) {
    if (client->data == NULL || client->data->state != ESTABLISHED) {
        return;
    }
    while (client->sendLeft != 0 && tcp_sndbuf(client->data) != 0) {
        const uint32_t length = client->sendLeft < tcp_sndbuf(client->data) ? client->sendLeft : tcp_sndbuf(client->data);

        if (tcp_write(client->data, client->toSend, length, TCP_WRITE_FLAG_COPY) != ERR_OK) {
            break;
        }
        client->toSend += length;
        client->sendLeft -= length;
    }
    tcp_output(client->data);
}

// A bit of everything
static void run(const int loops) {
    for (int i = 0; i < loops; i++) {
        const int count = packetCount;

        for (int j = 0; j < count; j++) {
            ip4_input(packets[j], &card);
        }
        packetCount -= count;
        memmove(packets, &packets[count], packetCount * sizeof(packets[0]));
        ftpServerPoll();
        for (int j = 0; j <= FTP_MAX_SESSIONS; j++) {
            sendMore(&clients[j]);
        }
        currentTime += 5;
        sys_check_timeouts();
    }
}

static bool hasReply(const Client* client, const char* code) {
    const char* line = strstr(client->replies, code);

    return line != NULL && (line == client->replies || line[-1] == '\n') && strchr(line, '\n') != NULL;
}

static bool waitReply(Client* client, const char* code) {
    for (int i = 0; i < 20000 && hasReply(client, code) == false; i++) {
        run(1);
    }
    if (hasReply(client, code) == false) {
        print("  No %s, only: %s\n", code, client->replies);
        return false;
    }
    return true;
}

static void sendCommand(Client* client, const char* command) {
    client->repliesLength = 0;
    client->replies[0]    = '\0';
    CHECK(tcp_write(client->control, command, strlen(command), TCP_WRITE_FLAG_COPY) == ERR_OK);
    CHECK(tcp_write(client->control, "\r\n", 2, TCP_WRITE_FLAG_COPY) == ERR_OK);
    tcp_output(client->control);
}

static bool command(Client* client, const char* text, const char* code) {
    sendCommand(client, text);
    return waitReply(client, code);
}

static struct tcp_pcb* connect(Client* client, const uint16_t port) {
    struct tcp_pcb* pcb = tcp_new();

    tcp_arg(pcb, client);
    CHECK(tcp_connect(pcb, &card.ip_addr, port, NULL) == ERR_OK);
    return pcb;
}

static bool connectClient(Client* client, const char* code) {
    memset(client, 0, sizeof(*client));
    client->control = connect(client, 21);
    tcp_recv(client->control, onReplies);
    tcp_err(client->control, onControlLost);
    return waitReply(client, code);
}

static Client* logIn(const int number) {
    Client* client = &clients[number];

    CHECK(connectClient(client, "220") && command(client, "USER " FTP_USER, "331") && command(client, "PASS " FTP_PASSWORD, "230"));
    return client;
}

static void openData(Client* client) {
    CHECK(command(client, "EPSV", "229"));
    client->receivedLength = 0;
    client->isDataClosed   = false;
    client->isDataLost     = false;
    client->data           = connect(client, atoi(strstr(client->replies, "|||") + 3));
    tcp_recv(client->data, onData);
    tcp_err(client->data, onDataLost);
}

static void startUpload(Client* client, const char* text, const uint8_t* data, const uint32_t size) {
    openData(client);
    CHECK(command(client, text, "150"));
    client->toSend   = data;
    client->sendLeft = size;
}

static bool endUpload(Client* client, const char* code) {
    for (int i = 0; i < 20000 && client->sendLeft != 0; i++) {
        run(1);
    }
    closeClientConnection(&client->data);
    return waitReply(client, code);
}

static bool upload(Client* client, const char* text, const uint8_t* data, const uint32_t size) {
    startUpload(client, text, data, size);
    return endUpload(client, "226");
}

static bool endDownload(Client* client) {
    const bool isDone = waitReply(client, "226");

    for (int i = 0; i < 20000 && client->isDataClosed == false; i++) {
        run(1);
    }
    CHECK(client->isDataClosed);
    closeClientConnection(&client->data);
    return isDone;
}

static bool download(Client* client, const char* text) {
    openData(client);
    CHECK(command(client, text, "150"));
    return endDownload(client);
}

static bool hasReceived(const Client* client, const uint8_t* data, const uint32_t size) {
    return client->receivedLength == size && memcmp(client->received, data, size) == 0;
}

static bool hasReceivedText(Client* client, const char* text) {
    client->received[client->receivedLength] = '\0';
    return strcmp((char*)client->received, text) == 0;
}

static void start(void) {
    ip4_addr_t address, mask;

    resetXbox(NO_MODCHIP, false);
    formatDisk();
    for (int i = 0; i < 4; i++) {
        for (int j = 0; j < DATA_SIZE; j++) {
            content[i][j] = i * 50 + j * 7 + (j >> 9);
        }
    }
    if (netif_default == NULL) {
        IP4_ADDR(&address, 10, 0, 0, 2);
        IP4_ADDR(&mask, 255, 255, 255, 0);
        lwip_init();
        netif_add(&card, &address, &mask, IP4_ADDR_ANY4, NULL, initCard, ip4_input);
        netif_set_default(&card);
        netif_set_up(&card);
    }
    memset(clients, 0, sizeof(clients));
    lostPackets = 0;
    CHECK(ftpServerStart());
}

// Like run_lwip() does when the network is stopped. The port of the server is used until then.
static void dropConnections(void) {
    while (tcp_active_pcbs != NULL) {
        tcp_abort(tcp_active_pcbs);
    }
    while (tcp_tw_pcbs != NULL) {
        tcp_abort(tcp_tw_pcbs);
    }
    run(2);
}

static void stop(void) {
    ftpServerStop();
    lostPackets = 0;
    run(20);
    for (int i = 0; i <= FTP_MAX_SESSIONS; i++) {
        closeClientConnection(&clients[i].control);
        closeClientConnection(&clients[i].data);
    }
    run(20);
    dropConnections();
    CHECK(tcp_listen_pcbs.listen_pcbs == NULL && tcp_bound_pcbs == NULL && packetCount == 0);
}

// Tests

static void testLogin(void) {
    Client* client = &clients[0];

    startTest("FTP: login");
    start();
    CHECK(connectClient(client, "220"));
    CHECK(command(client, "PWD", "530") && command(client, "EPSV", "530") && command(client, "DELE /E/a", "530"));
    CHECK(command(client, "USER someone", "331") && command(client, "PASS " FTP_PASSWORD, "530"));
    CHECK(command(client, "user " FTP_USER, "331") && command(client, "pass " FTP_PASSWORD, "230"));
    CHECK(command(client, "PWD", "257 \"/\"") && command(client, "FEAT", "211 ") && command(client, "HELLO", "502"));
    CHECK(command(client, "USER " FTP_USER, "331") && command(client, "PWD", "530")); // Logged out
    CHECK(command(client, "PASS 1", "530") && command(client, "PASS 2", "530") && command(client, "PASS 3", "530"));
    run(20);
    CHECK(client->isClosed && ftpServerGetConnections() == 0);
    stop();
}

static void testFolders(void) {
    Client* client;

    startTest("FTP: files and folders");
    start();
    client = logIn(0);
    CHECK(download(client, "NLST") && hasReceivedText(client, "C\r\nE\r\n"));
    CHECK(command(client, "CWD /X", "550") && command(client, "CWD e/", "250") && command(client, "PWD", "257 \"/e\""));
    CHECK(command(client, "MKD new folder", "257 \"/e/new folder\"") && command(client, "MKD NEW folder", "550"));
    CHECK(upload(client, "STOR new folder/a.bin", content[0], 1000));
    CHECK(command(client, "SIZE new folder/A.bin", "213 1000") && command(client, "SIZE new folder", "550"));
    CHECK(download(client, "LIST -la new folder") && hasReceivedText(client, "-rw-r--r-- 1 xbox xbox 1000 Jan 01 2002 a.bin\r\n"));
    CHECK(command(client, "RMD new folder", "550")); // Not empty
    CHECK(command(client, "RNTO x", "503") && command(client, "RNFR new folder/a.bin", "350") && command(client, "RNTO b.bin", "553"));
    CHECK(command(client, "RNFR new folder/a.bin", "350") && command(client, "RNTO new folder/b.bin", "250"));
    CHECK(command(client, "CWD ./new folder/../new folder/.", "250") && command(client, "PWD", "257 \"/e/new folder\""));
    CHECK(download(client, "NLST") && hasReceivedText(client, "b.bin\r\n"));
    CHECK(command(client, "DELE b.bin", "250") && command(client, "DELE b.bin", "550"));
    CHECK(download(client, "NLST") && hasReceivedText(client, ""));
    CHECK(command(client, "CDUP", "250") && command(client, "RMD new folder", "250") && command(client, "CWD new folder", "550"));
    CHECK(command(client, "CWD ../../..", "250") && command(client, "PWD", "257 \"/\""));

    // The drives themselves
    CHECK(command(client, "RMD E", "550") && command(client, "RNFR E", "550") && command(client, "MKD X", "550") && command(client, "DELE E", "550"));
    CHECK(command(client, "RETR /E/none", "550") && command(client, "RETR /E/TDATA", "550"));
    stop();
    CHECK(isDriveValid(false));
}

static void testTransfers(void) {
    static const uint32_t sizes[]   = {0, 1, 512, 16383, 16384, 16385, DATA_SIZE};
    static const uint32_t offsets[] = {1, 511, 512, 16384, 20001, DATA_SIZE - 1, DATA_SIZE};
    char                  text[50];
    Client*               client;

    startTest("FTP: transferred files, also when packets are lost");
    for (int lost = 0; lost < 2; lost++) {
        start();
        client      = logIn(0);
        lostPackets = lost ? 23 : 0;
        for (int i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
            CHECK(upload(client, "STOR /E/a.bin", content[i % 4], sizes[i])); // Replaces the last one
            CHECK(download(client, "RETR /E/a.bin") && hasReceived(client, content[i % 4], sizes[i]));
        }
        for (int i = 0; i < sizeof(offsets) / sizeof(offsets[0]); i++) {
            sprintf(text, "REST %u", offsets[i]);
            CHECK(command(client, text, "350") && download(client, "RETR /E/a.bin"));
            CHECK(hasReceived(client, &content[2][offsets[i]], DATA_SIZE - offsets[i]));
        }
        CHECK(command(client, "REST x", "501") && command(client, "REST 300001", "350"));
        openData(client);
        CHECK(command(client, "RETR /E/a.bin", "550"));
        CHECK(command(client, "REST 5", "350") && command(client, "STOR /E/a.bin", "504"));
        CHECK(download(client, "RETR /E/a.bin") && client->receivedLength == DATA_SIZE); // REST is only for the next one
        stop();
        CHECK(isDriveValid(false));
    }
}

static void testSeveralClients(void) {
    Client *receiver = &clients[2], *browser = &clients[3];
    char    text[50];

    startTest("FTP: several clients at the same time");
    start();
    for (int i = 0; i < 4; i++) {
        logIn(i);
    }
    CHECK(ftpServerGetConnections() == 4);
    CHECK(upload(browser, "STOR /E/old.bin", content[3], DATA_SIZE));

    for (int i = 0; i < 2; i++) {
        sprintf(text, "STOR /E/%d.bin", i);
        startUpload(&clients[i], text, content[i], DATA_SIZE - i * 1000);
    }
    openData(receiver);
    CHECK(command(receiver, "RETR /E/old.bin", "150"));
    // Another one can browse and change things in the meantime
    CHECK(clients[0].sendLeft != 0 && command(browser, "MKD /E/folder", "257") && command(browser, "SIZE /E/old.bin", "213 300000"));
    CHECK(command(browser, "SIZE /E/0.bin", "550")); // Not finished
    CHECK(clients[0].sendLeft != 0);
    for (int i = 0; i < 2; i++) {
        CHECK(endUpload(&clients[i], "226"));
    }
    CHECK(endDownload(receiver) && hasReceived(receiver, content[3], DATA_SIZE));
    for (int i = 0; i < 2; i++) {
        sprintf(text, "RETR /E/%d.bin", i);
        CHECK(download(browser, text) && hasReceived(browser, content[i], DATA_SIZE - i * 1000));
    }
    stop();
    CHECK(isDriveValid(false));
}

static void testConflicts(void) {
    Client *first, *second;

    startTest("FTP: clients that use the same files");
    start();
    first  = logIn(0);
    second = logIn(1);
    CHECK(command(first, "MKD /E/folder", "257") && upload(first, "STOR /E/a.bin", content[0], 50000));

    startUpload(first, "STOR /E/folder/a.bin", content[1], 100000);
    openData(second);
    CHECK(command(second, "STOR /E/FOLDER/A.BIN", "450") && command(second, "MKD /E/folder/a.bin", "450"));
    CHECK(command(second, "RMD /E/folder", "450"));
    CHECK(command(second, "RNFR /E/folder", "350") && command(second, "RNTO /E/renamed", "250")); // It's still the same folder
    CHECK(endUpload(first, "226") && download(second, "RETR /E/renamed/a.bin") && hasReceived(second, content[1], 100000));

    // Not a new file either, until it's finished
    startUpload(first, "STOR /E/b.bin", content[2], 1000);
    CHECK(command(second, "RNFR /E/a.bin", "350") && command(second, "RNTO /E/b.bin", "450"));
    CHECK(endUpload(first, "226"));

    // Being sent. Others can read it too.
    CHECK(upload(first, "STOR /E/a.bin", content[3], DATA_SIZE));
    openData(first);
    CHECK(command(first, "RETR /E/a.bin", "150"));
    CHECK(command(second, "DELE /E/a.bin", "450") && command(second, "RNFR /E/a.bin", "450") && hasReply(first, "226") == false);
    CHECK(download(second, "RETR /E/a.bin") && hasReceived(second, content[3], DATA_SIZE));
    CHECK(endDownload(first) && hasReceived(first, content[3], DATA_SIZE) && command(second, "DELE /E/a.bin", "250"));
    stop();
    CHECK(isDriveValid(false));
}

static void testLostClients(void) {
    Client *client, *other;

    startTest("FTP: a file that isn't complete doesn't replace the old one");
    start();
    other = logIn(1);
    CHECK(upload(other, "STOR /E/a.bin", content[0], 50000));
    for (int i = 0; i < 5; i++) {
        client = logIn(0);
        startUpload(client, "STOR /E/a.bin", content[1], 200000);
        run(5);
        client->sendLeft = 0;
        switch (i) {
        case 0: // Cancelled, with the Telnet codes
            CHECK(command(client, "\xff\xf4\xff\xf2"
                                  "ABOR",
                          "426") &&
                  waitReply(client, "226"));
            break;
        case 1: // Reset
            tcp_abort(client->data);
            CHECK(waitReply(client, "426"));
            break;
        case 2: // The client ended
            closeClientConnection(&client->control);
            run(20);
            break;
        case 3: // It doesn't send anything
            currentTime += 61 * 1000;
            CHECK(waitReply(client, "426"));
            break;
        case 4: // The user leaves the menu
            ftpServerStop();
            CHECK(waitReply(client, "421") && isDriveValid(false));
            dropConnections();
            CHECK(ftpServerStart());
            other = logIn(1);
            break;
        }
        closeClientConnection(&client->data);
        closeClientConnection(&client->control);
        run(20);
        CHECK(ftpServerGetConnections() == 1);
        CHECK(download(other, "RETR /E/a.bin") && hasReceived(other, content[0], 50000));
    }
    stop();
    CHECK(isDriveValid(false));
}

static void testLimits(void) {
    static char longLine[1100];
    Client*     last = &clients[FTP_MAX_SESSIONS];

    startTest("FTP: too many clients, and clients that do nothing");
    start();
    for (int i = 0; i < FTP_MAX_SESSIONS; i++) {
        logIn(i);
    }
    CHECK(connectClient(last, "421"));
    run(10);
    CHECK(last->isClosed && ftpServerGetConnections() == FTP_MAX_SESSIONS);
    closeClientConnection(&last->control);

    currentTime += 4 * 60 * 1000;
    CHECK(command(&clients[0], "NOOP", "200"));
    currentTime += 2 * 60 * 1000;
    run(20);
    CHECK(ftpServerGetConnections() == 1 && clients[1].isClosed && clients[0].isClosed == false);

    CHECK(command(&clients[0], "EPSV", "229")); // It never connects
    CHECK(command(&clients[0], "NLST", "150"));
    currentTime += 31 * 1000;
    CHECK(waitReply(&clients[0], "425") && command(&clients[0], "NLST", "425"));

    CHECK(command(&clients[0], "PORT 10,0,0,3,4,1", "501") && command(&clients[0], "PORT 10,0,0,2,0,25", "501")); // Only to itself
    CHECK(command(&clients[0], "PORT 10,0,0,2,4", "501") && command(&clients[0], "PORT 10,0,0,2,4,1", "200"));

    memset(longLine, 'a', sizeof(longLine) - 1);
    sendCommand(&clients[0], longLine);
    run(20);
    CHECK(ftpServerGetConnections() == 0);
    stop();
}

// lwIP keeps closed connections for two minutes
static void testManyFiles(void) {
    Client* client;
    int     count = 0;

    startTest("FTP: many files one after the other");
    start();
    client = logIn(0);
    CHECK(upload(client, "STOR /E/a.bin", content[0], 100));
    for (int i = 0; i < 200; i++) {
        CHECK(download(client, "RETR /E/a.bin") && hasReceived(client, content[0], 100));
    }
    for (struct tcp_pcb* pcb = tcp_tw_pcbs; pcb != NULL; pcb = pcb->next) {
        count++;
    }
    CHECK(count > 0 && count <= 40);
    stop();
}

static void testDriveFailures(void) {
    Client* client;

    startTest("FTP: a drive that fails");
    for (int writes = 0; writes < 20; writes++) {
        start();
        client = logIn(0);
        CHECK(upload(client, "STOR /E/a.bin", content[0], 50000));
        startUpload(client, "STOR /E/a.bin", content[1], 70000);
        xbox.writesLeft = writes;
        for (int i = 0; i < 20000 && hasReply(client, "452") == false && client->sendLeft != 0; i++) {
            run(1);
        }
        client->sendLeft = 0;
        closeClientConnection(&client->data);
        run(20);
        // 5 clusters, the chain map and the folder entry
        CHECK(hasReply(client, "452") || (writes >= 7 && hasReply(client, "226")));
        if (hasReply(client, "452")) {
            xbox.writesLeft = -1;
            CHECK(download(client, "RETR /E/a.bin") && (hasReceived(client, content[0], 50000) || writes >= 7));
        }
        xbox.writesLeft = -1;
        stop();
        CHECK(isDriveValid(true));
    }

    start();
    client = logIn(0);
    CHECK(upload(client, "STOR /E/a.bin", content[0], 50000));
    openData(client);
    xbox.diskFails = true;
    CHECK(command(client, "RETR /E/a.bin", "550"));
    xbox.diskFails = false;
    CHECK(command(client, "RETR /E/a.bin", "226"));
    stop();

    tsaHarddiskInfo[0].m_fDriveExists = 0;
    CHECK(ftpServerStart());
    client = logIn(0);
    CHECK(download(client, "LIST") && client->receivedLength == 0 && command(client, "CWD /E", "550"));
    stop();
}

void testFtp(void) {
    testLogin();
    testFolders();
    testTransfers();
    testSeveralClients();
    testConflicts();
    testLostClients();
    testLimits();
    testManyFiles();
    testDriveFailures();
}
