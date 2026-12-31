// SPDX-License-Identifier: GPL-2.0-or-later

// The FTP server, with the real lwIP. The clients are in the same lwIP: what it sends comes back to it.

#include "BootFATX.h"
#include "BootIde.h"
#include "FtpServer.h"
#include "damage.h"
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
uint32_t            currentTime;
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
    closeClientConnection(&client->data); // If the last command was refused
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
    // An empty file needs the connection too
    for (int i = 0; i < 20000 && (client->sendLeft != 0 || (client->data != NULL && client->data->state == SYN_SENT)); i++) {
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
    CHECK(download(client, "LIST -la new folder") && hasReceivedText(client, "-rw-r--r-- 1 xbox xbox 1000 Feb 02 2002 a.bin\r\n"));
    CHECK(command(client, "RMD new folder", "550")); // Not empty
    CHECK(command(client, "RNTO x", "503"));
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

// In the answers too
static bool hasFreeSpace(Client* client, const char* path, const uint64_t size) {
    char text[60], expected[40], shown[40];

    sprintf(text, "AVBL %s", path);
    sprintf(expected, size >= 1000000000 ? "213 %u%09u\r\n" : "213 %u\r\n", (uint32_t)(size >= 1000000000 ? size / 1000000000 : size), (uint32_t)(size % 1000000000));
    sprintf(shown, "250 OK. %u MB free.", (uint32_t)(size / 1048576));
    if (command(client, text, expected) == false) {
        return false;
    }
    sprintf(text, "CWD %s", path);
    return command(client, text, shown);
}

static void restart(void) {
    ftpServerStop();
    dropConnections();
    memset(clients, 0, sizeof(clients));
    CHECK(ftpServerStart());
}

static void testCacheDrives(void) {
    Client *client, *other;

    startTest("FTP: cache drives and free space");
    start();
    client = logIn(0);
    CHECK(command(client, "CWD /X", "550") && command(client, "AVBL /X", "550")); // Never formatted
    FATXFormatCacheDrives(0, false);
    restart();
    client = logIn(0);
    CHECK(command(client, "FEAT", "211") && command(client, "AVBL", "550") && command(client, "AVBL /", "550") && command(client, "AVBL /E/none", "550"));
    CHECK(download(client, "NLST") && hasReceivedText(client, "C\r\nE\r\nX\r\nY\r\nZ\r\n") && hasReply(client, "226 Done.\r\n"));
    run(400); // Until everything is counted
    CHECK(hasFreeSpace(client, "/C", countFreeSpace('C')) && hasFreeSpace(client, "/E", countFreeSpace('E')) && countFreeSpace('E') > 0xffffffff);
    for (char letter = 'X'; letter <= 'Z'; letter++) {
        const char     path[]     = {'/', letter, '\0'};
        const char     longPath[] = {'/', letter, '/', 'a', '\0'};
        const uint64_t before     = countFreeSpace(letter);

        CHECK(hasFreeSpace(client, path, before) && command(client, "MKD a", "257") && command(client, "CWD a", "250"));
        CHECK(upload(client, "STOR b.bin", content[letter - 'X'], DATA_SIZE) && before == countFreeSpace(letter) + 16384 * 20);
        CHECK(hasReply(client, "226 Done. 749 MB free."));
        CHECK(download(client, "RETR b.bin") && hasReceived(client, content[letter - 'X'], DATA_SIZE) && hasFreeSpace(client, longPath, before - 16384 * 20));
        CHECK(download(client, "LIST") && hasReply(client, "226 Done. 749 MB free."));
        CHECK(command(client, "RNFR b.bin", "350") && command(client, "RNTO /E/b.bin", "553") && command(client, "RMD .", "550"));
    }
    CHECK(download(client, "RETR /X/a/b.bin") && hasReceived(client, content[0], DATA_SIZE)); // They are different ones
    CHECK(command(client, "DELE /X/a/b.bin", "250") && command(client, "RMD /X/a", "250") && command(client, "RMD /X", "550") && hasFreeSpace(client, "/X", countFreeSpace('X')));

    // Replaced, continued, cancelled
    CHECK(upload(client, "STOR /E/a.bin", content[0], 100000) && upload(client, "STOR /E/a.bin", content[1], 20000) && upload(client, "APPE /E/a.bin", content[2], 50000));
    CHECK(hasFreeSpace(client, "/E", countFreeSpace('E')));
    startUpload(other = logIn(1), "STOR /E/a.bin", content[3], DATA_SIZE);
    run(8);
    CHECK(command(client, "AVBL /E", "213"));
    other->sendLeft = 0;
    CHECK(command(other, "ABOR", "426") && waitReply(other, "226") && hasFreeSpace(client, "/E", countFreeSpace('E')));
    stop();
    CHECK(isDriveValid(false));

    // It can't be read. The rest still works.
    CHECK(ftpServerStart());
    memset(clients, 0, sizeof(clients));
    client         = logIn(0);
    xbox.badSector = SECTOR_CACHE1 + 8 + 100;
    run(400);
    CHECK(command(client, "AVBL /X", "450") && command(client, "CWD /X", "250 OK.\r\n") && command(client, "AVBL /Y", "213"));
    stop();
}

static void testMoves(void) {
    Client *client, *other;

    startTest("FTP: moving files and folders");
    start();
    client = logIn(0);
    other  = logIn(1);
    CHECK(command(client, "MKD /E/one", "257") && command(client, "MKD /E/one/two", "257") && command(client, "MKD /E/onetwo", "257"));
    CHECK(upload(client, "STOR /E/a.bin", content[0], 50000) && upload(client, "STOR /E/one/b.bin", content[1], 20000));

    CHECK(command(client, "RNFR /E/a.bin", "350") && command(client, "RNTO /e/ONE/two/c.bin", "250 Moved"));
    CHECK(command(client, "SIZE /E/a.bin", "550") && download(client, "RETR /E/one/two/c.bin") && hasReceived(client, content[0], 50000));
    CHECK(command(client, "RNFR /E/one/two/c.bin", "350") && command(client, "RNTO /E/one/b.bin", "553")); // Never replaces a file
    CHECK(command(client, "RNFR /E/one/two/c.bin", "350") && command(client, "RNTO /E/none/c.bin", "550"));
    CHECK(command(client, "RNFR /E/one/two/c.bin", "350") && command(client, "RNTO /C/c.bin", "553"));
    CHECK(command(client, "RNFR /E/one/two/c.bin", "350") && command(client, "RNTO /C", "553"));
    CHECK(command(client, "RNFR /E/one/two/c.bin", "350") && command(client, "RNTO /", "553"));

    // Folders, with what they have
    CHECK(command(client, "RNFR /E/one", "350") && command(client, "RNTO /E/ONE/two/one", "553 A folder"));
    CHECK(command(client, "RNFR /E/one", "350") && command(client, "RNTO /E/one/one", "553 A folder"));
    CHECK(command(client, "RNFR /E/one", "350") && command(client, "RNTO /E/onetwo/three", "250 Moved")); // Only starts the same
    CHECK(download(client, "NLST /E/onetwo/three") && hasReceivedText(client, "two\r\nb.bin\r\n") && command(client, "CWD /E/one", "550"));
    CHECK(download(client, "RETR /E/onetwo/three/two/c.bin") && hasReceived(client, content[0], 50000));

    // While others use them
    startUpload(other, "STOR /E/onetwo/three/two/d.bin", content[2], 90000);
    CHECK(command(client, "RNFR /E/onetwo/three/b.bin", "350") && command(client, "RNTO /E/onetwo/three/two/d.bin", "450"));
    CHECK(command(client, "RNFR /E/onetwo/three/two", "350") && command(client, "RNTO /E/two", "250 Moved"));
    CHECK(endUpload(other, "226") && download(client, "RETR /E/two/d.bin") && hasReceived(client, content[2], 90000));
    openData(other);
    CHECK(command(other, "RETR /E/two/c.bin", "150") && command(client, "RNFR /E/two/c.bin", "450") && endDownload(other));
    stop();
    CHECK(isDriveValid(false));
}

static void testDates(void) {
    Client* client;

    startTest("FTP: dates");
    start();
    client = logIn(0);
    CHECK(upload(client, "STOR /E/a.bin", content[0], 1000) && command(client, "MKD /E/folder", "257"));
    CHECK(command(client, "MDTM /E/a.bin", "213 20020202101038"));
    CHECK(command(client, "MFMT 20260315235958 /E/a.bin", "213 Modify=20260315235958; /E/a.bin") && command(client, "MDTM /E/a.bin", "213 20260315235958"));
    CHECK(command(client, "MFMT 21271231000001.123 /E/folder", "213 Modify=21271231000001; /E/folder"));
    CHECK(command(client, "MDTM /E/folder", "213 21271231000000")); // Only even seconds
    CHECK(command(client, "MFMT 19991231235959 /E/a.bin", "501") && command(client, "MFMT 20261301000000 /E/a.bin", "501"));
    CHECK(command(client, "MFMT 20260100000000 /E/a.bin", "501") && command(client, "MFMT 2026010124 /E/a.bin", "501"));
    CHECK(command(client, "MFMT 20260101000000", "501") && command(client, "MFMT", "501") && command(client, "MFMT 20260101000000 /E/none", "550"));
    CHECK(command(client, "MFMT 20260101000000 /E", "550") && command(client, "MDTM /E", "550") && command(client, "MDTM /E/none", "550"));

    CHECK(command(client, "CWD /E/folder", "250") && upload(client, "STOR b.bin", content[0], 1000) && command(client, "MFMT 20260315235958 b.bin", "213"));
    CHECK(command(client, "MKD c", "257"));
    CHECK(download(client, "LIST") && hasReceivedText(client, "-rw-r--r-- 1 xbox xbox 1000 Mar 15 2026 b.bin\r\ndrwxr-xr-x 1 xbox xbox 0 Feb 02 2002 c\r\n"));
    CHECK(download(client, "MLSD") && hasReceivedText(client, "type=file;size=1000;modify=20260315235958; b.bin\r\ntype=dir;modify=20020202101038; c\r\n"));
    CHECK(download(client, "MLSD /") && hasReceivedText(client, "type=dir; C\r\ntype=dir; E\r\n"));
    CHECK(download(client, "LIST /") && hasReceivedText(client, "drwxr-xr-x 1 xbox xbox 0 Jan 01 2000 C\r\ndrwxr-xr-x 1 xbox xbox 0 Jan 01 2000 E\r\n"));
    openData(client);
    CHECK(command(client, "MLSD b.bin", "501") && command(client, "MLST b.bin", "250-Found:\r\n type=file;size=1000;modify=20260315235958; b.bin\r\n250 End"));
    // It moves with the file
    CHECK(command(client, "RNFR b.bin", "350") && command(client, "RNTO ../b.bin", "250") && command(client, "MDTM ../b.bin", "213 20260315235958"));
    stop();
    CHECK(isDriveValid(false));
}

static void testInterrupted(void) {
    Client * client, *other;
    char     text[50];
    uint32_t size;

    startTest("FTP: interrupted files that are continued");
    start();
    other = logIn(1);
    for (int i = 0; i < 10; i++) {
        const bool isAppended = i >= 5; // The other way to do it

        client                = logIn(0);
        startUpload(client, "STOR /E/a.bin", content[i % 4], DATA_SIZE);
        size = 0;
        for (int tries = 0; tries < 3; tries++) { // Interrupted three times
            run(8 + tries);
            CHECK(client->sendLeft != 0 && command(other, "RNFR /E/a.bin", tries == 0 ? "550" : "450"));
            client->sendLeft = 0;
            switch (i % 5) {
            case 0:
                CHECK(command(client, "ABOR", "426") && waitReply(client, "226"));
                break;
            case 1:
                tcp_abort(client->data);
                CHECK(waitReply(client, "426"));
                break;
            case 2:
                closeClientConnection(&client->control);
                break;
            case 3:
                currentTime += 61 * 1000;
                CHECK(waitReply(client, "426"));
                break;
            case 4: // The user leaves the menu
                ftpServerStop();
                dropConnections();
                CHECK(isDriveValid(false) && ftpServerStart());
                other = logIn(1);
                break;
            }
            closeClientConnection(&client->data);
            closeClientConnection(&client->control);
            run(20);
            CHECK(ftpServerGetConnections() == 1);

            // What's there is right, and there's more each time
            CHECK(download(other, "RETR /E/a.bin") && other->receivedLength > size && hasReceived(other, content[i % 4], other->receivedLength));
            size   = other->receivedLength;
            client = logIn(0);
            sprintf(text, "REST %u", size);
            CHECK(isAppended || command(client, text, "350"));
            startUpload(client, isAppended ? "APPE /E/a.bin" : "STOR /E/a.bin", &content[i % 4][size], DATA_SIZE - size);
        }
        CHECK(endUpload(client, "226") && download(other, "RETR /E/a.bin") && hasReceived(other, content[i % 4], DATA_SIZE));
        CHECK(command(client, "DELE /E/a.bin", "250"));
        closeClientConnection(&client->control);
        run(20);
        CHECK(isDriveValid(false));
    }

    startTest("FTP: a client that lost the network and is back");
    client = logIn(0);
    startUpload(client, "STOR /E/a.bin", content[0], DATA_SIZE);
    run(8);
    client->sendLeft = 0;
    currentTime += 10 * 1000;
    logIn(2);
    CHECK(command(&clients[2], "SIZE /E/a.bin", "550") && ftpServerGetConnections() == 3); // It may only be slow
    closeClientConnection(&clients[2].control);
    currentTime += 16 * 1000;
    logIn(2);
    CHECK(hasReply(client, "421") && ftpServerGetConnections() == 2 && command(&clients[2], "SIZE /E/a.bin", "213"));
    size = atoi(&clients[2].replies[4]);
    CHECK(size > 0 && size < DATA_SIZE && upload(&clients[2], "APPE /E/a.bin", &content[0][size], DATA_SIZE - size));
    CHECK(download(other, "RETR /E/a.bin") && hasReceived(other, content[0], DATA_SIZE));
    closeClientConnection(&client->data);
    closeClientConnection(&client->control);
    closeClientConnection(&clients[2].control);
    run(20);

    startTest("FTP: files that can't be continued");
    client = logIn(0);
    CHECK(upload(client, "APPE /E/new.bin", content[0], 1000) && command(client, "SIZE /E/new.bin", "213 1000")); // Nothing to continue
    CHECK(upload(client, "APPE /E/new.bin", content[0], 0) && command(client, "SIZE /E/new.bin", "213 1000"));
    openData(client);
    CHECK(command(client, "REST 999", "350") && command(client, "STOR /E/new.bin", "554"));
    CHECK(command(client, "REST 1001", "350") && command(client, "STOR /E/new.bin", "554"));
    CHECK(command(client, "REST 1000", "350") && command(client, "STOR /E/none.bin", "554") && command(client, "APPE /E/UDATA", "553"));
    // Nothing was received
    CHECK(command(client, "STOR /E/empty.bin", "150") && command(client, "ABOR", "426") && command(client, "SIZE /E/empty.bin", "550"));
    // While others use it
    openData(other);
    CHECK(upload(client, "STOR /E/a.bin", content[1], DATA_SIZE) && command(other, "RETR /E/a.bin", "150"));
    openData(client);
    CHECK(command(client, "APPE /E/a.bin", "450") && endDownload(other));
    // The drive fails: the first part is still there
    startUpload(client, "APPE /E/new.bin", &content[0][1000], 100000);
    xbox.writesLeft = 2;
    CHECK(waitReply(client, "452"));
    xbox.writesLeft  = -1;
    client->sendLeft = 0;
    CHECK(download(client, "RETR /E/new.bin") && hasReceived(client, content[0], 1000));
    stop();
    CHECK(isDriveValid(true));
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
        CHECK(command(client, "REST 5", "350") && command(client, "STOR /E/a.bin", "554"));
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

    driveInfo[0].exists = false;
    CHECK(ftpServerStart());
    client = logIn(0);
    CHECK(download(client, "LIST") && client->receivedLength == 0 && command(client, "CWD /E", "550"));
    stop();
}

static void testUsbDrives(void) {
    static const UsbFormat formats[] = {USB_FAT12, USB_FAT16, USB_FAT32, USB_EXFAT, USB_FATX};
    Client *               client, *other;
    char                   text[60];
    uint32_t               size;

    startTest("FTP: USB drives");
    for (int i = 0; i < sizeof(formats) / sizeof(formats[0]); i++) {
        const bool isFatx = formats[i] == USB_FATX;

        start();
        client = logIn(0);
        CHECK(command(client, "CWD /usb0", "550") && download(client, "NLST /") && hasReceivedText(client, "C\r\nE\r\n"));
        plugUsbDrive(formats[i]);
        CHECK(download(client, "NLST /") && hasReceivedText(client, "C\r\nE\r\nusb0\r\n"));
        CHECK(command(client, "CWD /USB0", "250") && command(client, "CWD /usb1", "550") && command(client, "RMD /usb0", "550") && command(client, "RNFR /usb0", "550"));
        CHECK(command(client, "MKD folder", "257") && command(client, "MKD Folder", "550") && upload(client, "STOR Folder/a long name.bin", content[0], DATA_SIZE));
        CHECK(command(client, "SIZE folder/A long name.bin", "213 300000") && command(client, "RMD folder", "550"));
        CHECK(download(client, "RETR /usb0/folder/a long name.bin") && hasReceived(client, content[0], DATA_SIZE));
        CHECK(command(client, "REST 70001", "350") && download(client, "RETR folder/a long name.bin") && hasReceived(client, &content[0][70001], DATA_SIZE - 70001));
        CHECK(command(client, "MFMT 20261229123456 folder/a long name.bin", "213") && command(client, "MDTM folder/a long name.bin", "213 20261229123456"));
        CHECK(download(client, "MLSD folder") && hasReceivedText(client, "type=file;size=300000;modify=20261229123456; a long name.bin\r\n"));

        // Replaced, continued and moved
        CHECK(upload(client, "STOR folder/a long name.bin", content[1], 100) && command(client, "SIZE folder/a long name.bin", "213 100"));
        CHECK(upload(client, "APPE folder/a long name.bin", &content[1][100], 99900) && command(client, "REST 100000", "350"));
        CHECK(upload(client, "STOR folder/a long name.bin", &content[1][100000], 100000));
        CHECK(command(client, "RNFR folder/a long name.bin", "350") && command(client, "RNTO moved.bin", "250") && command(client, "SIZE folder/a long name.bin", "550"));
        CHECK(download(client, "RETR moved.bin") && hasReceived(client, content[1], 200000));
        CHECK(command(client, "RNFR moved.bin", "350") && command(client, "RNTO /E/moved.bin", "553") && command(client, "RNFR folder", "350") && command(client, "RNTO folder/x", "553"));
        openData(client);
        CHECK(command(client, isFatx ? "STOR a+b" : "STOR a?b", "553") && command(client, "STOR folder", "553") && command(client, "APPE /usb0", "553"));
        CHECK(upload(client, "STOR empty", content[0], 0) && command(client, "SIZE empty", "213 0"));

        // Interrupted
        startUpload(client, "STOR part.bin", content[2], DATA_SIZE);
        run(8);
        client->sendLeft = 0;
        CHECK(command(client, "ABOR", "426") && waitReply(client, "226") && command(client, "SIZE part.bin", "213"));
        size = atoi(&client->replies[4]);
        CHECK(size > 0 && size < DATA_SIZE && upload(client, "APPE part.bin", &content[2][size], DATA_SIZE - size));
        CHECK(download(client, "RETR part.bin") && hasReceived(client, content[2], DATA_SIZE));
        CHECK(command(client, "DELE moved.bin", "250") && command(client, "RMD folder", "250") && command(client, "DELE part.bin", "250"));

        // More than one cluster of an exFAT folder, while it's being used
        CHECK(command(client, "MKD many", "257"));
        startUpload(other = logIn(1), "STOR /usb0/many/slow.bin", content[3], DATA_SIZE);
        run(5);
        CHECK(command(client, "MKD inside", "257") && command(client, "RNFR many", "350") && command(client, "RNTO inside/many", "250") && command(client, "RMD inside/many", "450"));
        for (int j = 0; j < 40; j++) {
            sprintf(text, "MKD inside/many/a folder with a long name %d", j);
            CHECK(command(client, text, "257"));
        }
        CHECK(endUpload(other, "226") && download(other, "RETR /usb0/inside/many/slow.bin") && hasReceived(other, content[3], DATA_SIZE));
        closeClientConnection(&other->control);
        run(20);
        CHECK(command(client, "SIZE inside/many/slow.bin", "213 300000") && command(client, "CWD inside/many/a folder with a long name 39", "250") && command(client, "CWD /usb0", "250"));

        run(100);
        CHECK(hasFreeSpace(client, "/usb0", countUsbFreeSpace(formats[i])));

        // Several at once, on both drives
        for (int j = 1; j < 4; j++) {
            logIn(j);
            sprintf(text, j == 3 ? "STOR /E/%d.bin" : "STOR /usb0/number %d.bin", j);
            startUpload(&clients[j], text, content[j], DATA_SIZE);
        }
        CHECK(command(client, "MKD while they write", "257") && command(client, "RNFR number 1.bin", "550"));
        for (int j = 1; j < 4; j++) {
            CHECK(endUpload(&clients[j], "226"));
        }
        for (int j = 1; j < 4; j++) {
            sprintf(text, j == 3 ? "RETR /E/%d.bin" : "RETR /usb0/number %d.bin", j);
            openData(&clients[j]);
            CHECK(command(&clients[j], text, "150"));
        }
        for (int j = 1; j < 4; j++) {
            CHECK(endDownload(&clients[j]) && hasReceived(&clients[j], content[j], DATA_SIZE));
        }
        CHECK(hasFreeSpace(client, "/usb0", countUsbFreeSpace(formats[i])));
        stop();
        CHECK(isDriveValid(false) && (isFatx || isUsbDriveValid(false)));
        unplugUsbDrive();
    }

    startTest("FTP: USB drives that are unplugged");
    for (int i = 0; i < sizeof(formats) / sizeof(formats[0]); i++) {
        start();
        plugUsbDrive(formats[i]);
        client = logIn(0);
        other  = logIn(1);
        logIn(2);
        logIn(3);
        CHECK(upload(client, "STOR /usb0/old.bin", content[0], 200000));
        startUpload(client, "STOR /usb0/new.bin", content[1], DATA_SIZE);
        startUpload(other, "STOR /E/new.bin", content[1], DATA_SIZE);
        openData(&clients[2]);
        CHECK(command(&clients[2], "RETR /usb0/old.bin", "150") && command(&clients[3], "CWD /usb0", "250"));
        run(3);
        unplugUsbDrive();
        if (i % 2 == 0) {
            replugUsbDrive(); // Before anyone noticed
        }
        run(1);
        CHECK(waitReply(client, "426") && waitReply(&clients[2], "426") && endUpload(other, "226"));
        run(10);
        CHECK(clients[2].isDataLost && clients[2].receivedLength < 200000); // Not like the end of a file
        closeClientConnection(&client->data);
        closeClientConnection(&clients[2].data);
        client->sendLeft = 0;
        openData(&clients[3]);
        if (i % 2 != 0) {
            CHECK(command(&clients[3], "LIST", "550") && command(client, "SIZE /usb0/old.bin", "550"));
            replugUsbDrive();
        }
        CHECK(download(&clients[3], "NLST") && hasReceivedText(&clients[3], "old.bin\r\n"));
        CHECK(download(other, "RETR /usb0/old.bin") && hasReceived(other, content[0], 200000) && command(client, "SIZE /usb0/new.bin", "550"));
        CHECK(upload(client, "STOR /usb0/new.bin", content[1], DATA_SIZE) && download(client, "RETR /usb0/new.bin") && hasReceived(client, content[1], DATA_SIZE));
        unplugUsbDrive();

        // Another one in the same place
        plugUsbDrive(formats[(i + 1) % 5]);
        CHECK(command(client, "SIZE /usb0/old.bin", "550") && upload(client, "STOR /usb0/x.bin", content[3], 1000));

        // It stops answering
        startUpload(client, "STOR /usb0/new.bin", content[1], DATA_SIZE);
        failUsbDrive(5);
        CHECK(waitReply(client, "452"));
        client->sendLeft = 0;
        CHECK(command(client, "SIZE /usb0/x.bin", "550") && command(client, "SIZE /E/new.bin", "213"));
        stop();
        unplugUsbDrive();
        CHECK(isDriveValid(false));
    }

    startTest("FTP: files on USB drives that can't be used");
    start();
    client = logIn(0);
    plugUsbDrive(USB_EMPTY);
    CHECK(command(client, "CWD /usb0", "550") && command(client, "MKD /usb0/a", "550"));
    unplugUsbDrive();
    for (int i = 0; i < 2; i++) {
        plugUsbDrive(i == 0 ? USB_FAT32 : USB_EXFAT);
        addUsbFile("euro#.bin", 1000);
        addUsbFile("euro#x.bin", 1000);
        addUsbFile("euro#x.bin", 2000); // Same name, once the character is replaced
        addUsbFile("too big.bin", 0xffffffff);
        CHECK(command(client, "SIZE /usb0/euro?.bin", "213 1000") && command(client, "SIZE /usb0/euro?x.bin", "550") && command(client, "DELE /usb0/euro?x.bin", "550"));
        CHECK(command(client, "SIZE /usb0/too big.bin", "550") && command(client, "DELE /usb0/too big.bin", "550"));
        openData(client);
        CHECK(command(client, "RETR /usb0/too big.bin", "550") && command(client, "STOR /usb0/too big.bin", "550") && command(client, "RETR /usb0/SHORT1~1.BIN", "550"));
        CHECK(command(client, "RNFR /usb0/too big.bin", "350") && command(client, "RNTO /usb0/renamed.bin", "250") && command(client, "SIZE /usb0/renamed.bin", "550 Files"));
        unplugUsbDrive();
    }

    // Without a hard drive
    driveInfo[0].exists = false;
    restart();
    client = logIn(0);
    plugUsbDrive(USB_FAT32);
    CHECK(download(client, "NLST /") && hasReceivedText(client, "usb0\r\n") && upload(client, "STOR /usb0/a", content[0], 5000));
    stop();
    unplugUsbDrive();
}

static void testDamagedCommands(void) {
    static const char* const commands[] = {"CWD /E/", "CWD ..", "PWD", "EPSV", "PASV", "LIST", "LIST /E/UDATA", "MLSD /E", "MLST /E/a", "SIZE /E/a", "MDTM /E/a",
                                           "MFMT 20260101120000 /E/a", "RNFR /E/a", "RNTO /E/b", "DELE /E/b", "MKD /E/new", "RMD /E/new", "REST 100", "RETR /E/a",
                                           "STOR /E/a", "APPE /E/a", "TYPE I", "FEAT", "OPTS UTF8 ON", "NOOP", "SYST", "ABOR", "STAT /E", "NLST -la /E", "HELP"};
    Client*                  client;

    startTest("FTP: random commands");
    start();
    client = logIn(0);
    CHECK(upload(client, "STOR /E/a", content[0], 5000));
    for (int i = 0; i < 4000; i++) {
        char     text[1000];
        uint32_t size;

        startRandom(i);
        if (client->control == NULL || client->isClosed) { // It was too much for the server
            closeClientConnection(&client->control);
            closeClientConnection(&client->data);
            run(20);
            client = logIn(0);
        }
        strcpy(text, commands[pickRandom(sizeof(commands) / sizeof(commands[0]))]);
        size = strlen(text);
        if (pickRandom(3) != 0) {
            size = damageText(text, size, sizeof(text) - 1);
        }
        text[size] = '\0';
        if (client->control->state == ESTABLISHED && tcp_sndbuf(client->control) > size + 2) {
            sendCommand(client, text);
        }
        run(2 + pickRandom(10));
        if (hasReply(client, "229") && pickRandom(2) == 0) { // For the next command
            closeClientConnection(&client->data);
            client->receivedLength = 0;
            client->data           = connect(client, atoi(strstr(client->replies, "|||") + 3));
            tcp_recv(client->data, onData);
            tcp_err(client->data, onDataLost);
            client->toSend   = content[1];
            client->sendLeft = pickRandom(9000);
        } else if (pickRandom(6) == 0) {
            closeClientConnection(&client->data);
        }
    }
    stop();
}

void testFtp(void) {
    testLogin();
    testFolders();
    testCacheDrives();
    testMoves();
    testDates();
    testTransfers();
    testInterrupted();
    testSeveralClients();
    testConflicts();
    testLostClients();
    testLimits();
    testManyFiles();
    testDriveFailures();
    testUsbDrives();
    testDamagedCommands();
}
