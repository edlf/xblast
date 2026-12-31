// SPDX-License-Identifier: GPL-2.0-or-later

#include "FlashDriver.h"
#include "ModchipControl.h"
#include "WebServerOps.h"
#include "WebUpload.h"
#include "fakeFlash.h"
#include "fakes.h"
#include "httpd.h"
#include "lwip/apps/fs.h"
#include "lwip/priv/tcp_priv.h"
#include "lwip/timeouts.h"
#include "string.h"
#include "tests.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/modchip/UserBanks.h"
#include "xblast/settings/xblastSettingsDefs.h"
#include <stdio.h>
#include <stdlib.h>

#define KEY      "----WebKitFormBoundary7MA4YWxkTrZu0gW"
#define BIG_BIOS (1024 * 1024)

WebServerOps    currentWebServerOp;

static uint8_t  file[BIG_BIOS + 1];
static uint8_t  form[BIG_BIOS + 2000];
static uint32_t formLength;
static uint8_t  received[BIG_BIOS];
static uint32_t receivedSize; // 0 if there was none
static bool     isMemoryFull;
static char     openedPage[30];
static char     answer[64];
static int      first, second; // Two connections

// The other side

bool            newPostProcessData(const uint8_t* buffer, uint32_t size) {
    if (isMemoryFull) {
        return false;
    }
    CHECK(receivedSize == 0 && size <= sizeof(received));
    memcpy(received, buffer, size);
    receivedSize = size;
    return true;
}

err_t fs_open(struct fs_file* page, const char* name) {
    static const char text[] = "<body>{bank}</body>";

    strcpy(openedPage, name);
    page->data  = text;
    page->len   = strlen(text);
    page->index = page->len;
    return ERR_OK;
}

static void start(WebServerOps operation) {
    webUploadReset();
    currentWebServerOp = operation;
    receivedSize       = 0;
    isMemoryFull       = false;
    formLength         = 0;
}

static void add(const void* data, uint32_t length) {
    memcpy(&form[formLength], data, length);
    formLength += length;
}

static void addText(const char* text) {
    add(text, strlen(text));
}

static void addName(const char* name) {
    addText("--" KEY "\r\nContent-Disposition: form-data; name=\"biosname\"\r\n\r\n");
    addText(name);
    addText("\r\n");
}

static void addFile(const char* name, uint32_t size) {
    addText("--" KEY "\r\nContent-Disposition: form-data; name=\"biosbin\"; filename=\"");
    addText(name);
    addText("\"\r\nContent-Type: application/octet-stream\r\n\r\n");
    add(file, size);
    addText("\r\n");
}

static void addEnd(void) {
    addText("--" KEY "--\r\n");
}

static bool begin(void* connection, const char* contentType, int length) {
    char     headers[300];
    uint8_t  isAutomatic = 1;
    uint16_t size        = sprintf(headers, "HTTP/1.1\r\nHost: 192.168.1.5\r\nContent-Length: %d\r\n%s\r\nAccept: */*", length, contentType);

    memset(answer, 0, sizeof(answer));
    return httpd_post_begin(connection, "/0", headers, size, length, answer, sizeof(answer), &isAutomatic) == ERR_OK;
}

static bool send(void* connection, uint32_t offset, uint32_t length, uint32_t packetSize) {
    for (uint32_t sent = 0; sent < length; sent += packetSize) {
        const uint32_t size   = length - sent < packetSize ? length - sent : packetSize;
        struct pbuf*   packet = pbuf_alloc(PBUF_RAW, size, PBUF_POOL);

        CHECK(packet != NULL && pbuf_take(packet, &form[offset + sent], size) == ERR_OK);
        if (httpd_post_receive_data(connection, packet) != ERR_OK) {
            return false;
        }
    }
    return true;
}

static bool finish(void* connection, const char* page) {
    memset(answer, 0, sizeof(answer));
    httpd_post_finished(connection, answer, sizeof(answer));
    return strcmp(answer, page) == 0;
}

static bool upload(const char* page) {
    CHECK(begin(&first, "Content-Type: multipart/form-data; boundary=" KEY, formLength));
    CHECK(send(&first, 0, formLength, 1460));
    return finish(&first, page);
}

static bool isReceived(uint32_t size) {
    return receivedSize == size && memcmp(received, file, size) == 0 && webUploadIsOver();
}

static void testSizes(void) {
    static const uint32_t sizes[] = {256 * 1024, 512 * 1024, BIG_BIOS};
    static const uint32_t wrong[] = {0, 1, 256, 256 * 1024 - 1, 256 * 1024 + 1, BIG_BIOS - 1};

    startTest("Net flash: files of the right size");
    for (int i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        start(WebServerOps_BIOSFlash);
        addName("");
        addFile("bios.bin", sizes[i]);
        addEnd();
        CHECK(webUploadIsOver() == false && upload("/ok.html") && isReceived(sizes[i]));
    }
    for (int i = 0; i < sizeof(wrong) / sizeof(wrong[0]); i++) {
        start(WebServerOps_BIOSFlash);
        addFile("bios.bin", wrong[i]);
        addEnd();
        CHECK(upload("/fail.html") && receivedSize == 0 && webUploadIsOver() == false);
    }

    for (WebServerOps operation = WebServerOps_EEPROMFlash; operation <= WebServerOps_HDD1Lock; operation++) {
        const bool isEeprom = operation == WebServerOps_EEPROMFlash;

        start(operation);
        addFile("eeprom.bin", 255);
        addEnd();
        CHECK(upload(isEeprom ? "/failEEPROM.html" : "/failHDDLOCK.html") && receivedSize == 0);
        formLength = 0;
        addFile("eeprom.bin", 256); // The second try is good
        addEnd();
        CHECK(upload(isEeprom ? "/okEEPROM.html" : "/okHDDLOCK.html") && isReceived(256));
    }

    startTest("Net flash: files with anything in them");
    memcpy(&file[1000], "\r\n\r\n; name=\"biosname\"\r\n--\r\n--"
                        "----WebKitFormBoundary",
           53);
    memset(&file[2000], '-', 3000);
    file[0]              = '\r';
    file[256 * 1024 - 2] = '\r';
    file[256 * 1024 - 1] = '\n';
    start(WebServerOps_BIOSFlash);
    addFile("biosname", 256 * 1024);
    addEnd();
    strcpy(xblastSettings.OSsettings.biosName512Bank, "old");
    currentFlashBank = FlashBank_512Bank;
    CHECK(upload("/ok.html") && isReceived(256 * 1024) && strcmp(xblastSettings.OSsettings.biosName512Bank, "biosname") == 0);
}

static bool uploadNamed(const char* typed, const char* fileName, const char* result) {
    start(WebServerOps_BIOSFlash);
    addName(typed);
    addFile(fileName, 256 * 1024);
    addEnd();
    return upload("/ok.html") && isReceived(256 * 1024) && strcmp(UserBanks_getNextName(), result) == 0;
}

static void testNames(void) {
    static const char name[] = "1234567890123456789012345";
    char              text[30];

    startTest("Net flash: names of the banks");
    currentFlashBank = FlashBank_256Bank;
    for (int length = 0; length <= 25; length++) {
        const int kept = length < 20 ? length : 20;

        start(WebServerOps_BIOSFlash);
        strcpy(xblastSettings.OSsettings.biosName256Bank, "old");
        memcpy(text, name, length);
        text[length] = '\0';
        if (length % 2) { // Any order
            addName(text);
        }
        addFile("bios.bin", 256 * 1024);
        if (length % 2 == 0) {
            addName(text);
        }
        addEnd();
        CHECK(upload("/ok.html") && isReceived(256 * 1024));
        text[kept] = '\0';
        CHECK(strcmp(xblastSettings.OSsettings.biosName256Bank, length == 0 ? "bios" : text) == 0);
    }

    // The name isn't changed without a new BIOS
    start(WebServerOps_BIOSFlash);
    strcpy(xblastSettings.OSsettings.biosName256Bank, "old");
    addName("new");
    addFile("bios.bin", 10);
    addEnd();
    CHECK(upload("/fail.html") && strcmp(xblastSettings.OSsettings.biosName256Bank, "old") == 0);

    // The settings only have the names of these banks
    start(WebServerOps_BIOSFlash);
    currentFlashBank = FlashBank_Xenium256Bank2;
    strcpy(xblastSettings.OSsettings.biosName512Bank, "old");
    addName("new");
    addFile("bios.bin", 256 * 1024);
    addEnd();
    CHECK(upload("/ok.html") && strcmp(xblastSettings.OSsettings.biosName256Bank, "old") == 0 && strcmp(xblastSettings.OSsettings.biosName512Bank, "old") == 0);
    CHECK(strcmp(UserBanks_getNextName(), "new") == 0); // For the list of PrometheOS
    currentFlashBank = FlashBank_OSBank;
    CHECK(uploadNamed("name", "xblast.bin", "name") && strcmp(xblastSettings.OSsettings.biosName512Bank, "old") == 0);
    currentFlashBank = FlashBank_512Bank;
}

static void testFileNames(void) {
    static const char* const names[][3] = {
        // Typed, name of the file, result
        {           "",                               "Evox M8+ v1.6.bin",                           "Evox M8+ v1.6"},
        {           "",                                            "BIOS",                                    "BIOS"},
        {           "",                                     ".hidden.bin",                                 ".hidden"},
        {           "",                        "a\\b\xC3\xA9\x01\x7F.bin",                                 "a_b____"},
        {           "", "1234567890123456789012345678901234567890123.bin", "123456789012345678901234567890123456789"},
        {    "My BIOS",                                       "other.bin",                                 "My BIOS"},
        {"iND 5004.67",                                       "other.bin",                             "iND 5004.67"},
        {    "a\"b\\c",                                       "other.bin",                                   "a_b_c"},
        {           "",                                                "",                                    "BIOS"},
    };

    startTest("Net flash: a BIOS gets the name of its file, if none was typed");
    currentFlashBank = FlashBank_512Bank;
    for (int i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        strcpy(xblastSettings.OSsettings.biosName512Bank, "BIOS");
        CHECK(uploadNamed(names[i][0], names[i][1], names[i][2]));
        CHECK(strncmp(xblastSettings.OSsettings.biosName512Bank, names[i][2], 20) == 0 && xblastSettings.OSsettings.biosName512Bank[20] == '\0');
    }

    // Without the name of the file
    start(WebServerOps_BIOSFlash);
    addText("--" KEY "\r\nContent-Disposition: form-data; name=\"biosbin\"\r\n\r\n");
    add(file, 256 * 1024);
    addText("\r\n");
    addEnd();
    strcpy(xblastSettings.OSsettings.biosName512Bank, "old");
    CHECK(upload("/ok.html") && strcmp(UserBanks_getNextName(), "BIOS") == 0 && strcmp(xblastSettings.OSsettings.biosName512Bank, "old") == 0);
}

static void testBadUploads(void) {
    static const char* const good[] = {
        "Content-Type: multipart/form-data; boundary=" KEY,
        "Content-Type: multipart/form-data; boundary=\"" KEY "\"",
        "Content-Type: multipart/form-data; boundary=" KEY "; charset=utf-8",
    };
    static const char* const bad[] = {
        "Content-Type: application/x-www-form-urlencoded",
        "Content-Type: multipart/form-data; boundary=",
        "Content-Type: multipart/form-data; boundary=\"\"",
    };

    startTest("Net flash: requests that aren't a form with a file");
    start(WebServerOps_BIOSFlash);
    addFile("bios.bin", 256 * 1024);
    addEnd();
    for (int i = 0; i < sizeof(good) / sizeof(good[0]); i++) {
        webUploadReset();
        receivedSize = 0;
        CHECK(begin(&first, good[i], formLength) && send(&first, 0, formLength, 1460) && finish(&first, "/ok.html") && isReceived(256 * 1024));
    }
    webUploadReset();
    receivedSize = 0;
    for (int i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        CHECK(begin(&first, bad[i], formLength) == false && strcmp(answer, "/fail.html") == 0);
    }
    CHECK(begin(&first, good[0], -1) == false && begin(&first, good[0], BIG_BIOS + 513) == false && begin(&first, good[0], BIG_BIOS + 512));

    // More than it announced
    addText("more");
    formLength = BIG_BIOS + 600;
    CHECK(begin(&first, good[0], 1000) && send(&first, 0, formLength, 1000) == false && receivedSize == 0);

    startTest("Net flash: connections that are lost");
    start(WebServerOps_BIOSFlash);
    addName("name");
    addFile("bios.bin", 256 * 1024);
    addEnd();
    for (uint32_t length = 0; length < formLength - 10; length += length < 400 ? 1 : 26001) {
        CHECK(begin(&first, good[0], formLength) && send(&first, 0, length, 1460));
        CHECK(finish(&first, "/fail.html") && receivedSize == 0 && webUploadIsOver() == false);
    }

    // The first one is never heard of again
    CHECK(begin(&first, good[0], formLength) && send(&first, 0, 5000, 1000));
    CHECK(begin(&second, good[0], formLength) && send(&second, 0, 3000, 1000));
    CHECK(send(&first, 5000, 1000, 1000) == false && finish(&first, "/fail.html"));
    CHECK(send(&second, 3000, formLength - 3000, 1000) && finish(&second, "/ok.html") && isReceived(256 * 1024));
    // One file is enough
    CHECK(begin(&first, good[0], formLength) == false && strcmp(answer, "/fail.html") == 0 && isReceived(256 * 1024));

    startTest("Net flash: not enough memory");
    start(WebServerOps_EEPROMFlash);
    addFile("eeprom.bin", 256);
    addEnd();
    isMemoryFull = true;
    CHECK(upload("/failEEPROM.html") && webUploadIsOver() == false);

    startTest("Net flash: cancelled on the console during an upload");
    start(WebServerOps_BIOSFlash);
    addFile("bios.bin", 256 * 1024);
    addEnd();
    CHECK(begin(&first, good[0], formLength) && send(&first, 0, 5000, 1000));
    currentWebServerOp = WebServerOps_NoOp;
    send(&first, 5000, formLength - 5000, 1000);
    CHECK(finish(&first, "") && receivedSize == 0 && webUploadIsOver() == false);
    CHECK(begin(&first, good[0], formLength) == false && answer[0] == '\0');
}

static bool isBankShown(const char* expected) {
    struct fs_file page;
    char           text[400];

    start(WebServerOps_BIOSFlash);
    CHECK(fs_open_custom(&page, "/index.html") && page.index == page.len && page.len < sizeof(text));
    memcpy(text, page.data, page.len);
    text[page.len] = '\0';
    return strcmp(text, expected) == 0;
}

static void testShownBank(void) {
    startTest("Net flash: the first page shows the bank and its size");
    resetXbox(MODCHIP_ID_V1, false);
    currentFlashBank = FlashBank_256Bank;
    CHECK(isBankShown("<body>Bank to flash: <b>256KB bank</b><br>Size: <b>256KB</b><br>Size of the file: <b>256KB</b></body>"));
    currentFlashBank = FlashBank_512Bank;
    CHECK(isBankShown("<body>Bank to flash: <b>512KB bank</b><br>Size: <b>512KB</b><br>Size of the file: <b>256KB</b> or <b>512KB</b>. A smaller file is repeated to fill the bank.</body>"));
    currentFlashBank = FlashBank_OSBank;
    CHECK(isBankShown("<body>Bank to flash: <b>XBlast OS</b><br>Size: <b>256KB</b><br>Size of the file: <b>256KB</b>. Only XBlast OS can be flashed there.</body>"));

    resetXbox(NO_MODCHIP, false);
    resetXeniumFlash(1);
    Flash_Init();
    identifyModchipHardware();
    currentFlashBank = FlashBank_Xenium1MBBank;
    CHECK(isBankShown("<body>Bank to flash: <b>1MB bank</b><br>Size: <b>1024KB</b><br>Size of the file: <b>256KB</b>, <b>512KB</b> or <b>1024KB</b>. A smaller file is repeated to fill the bank.</body>"));
    currentFlashBank = FlashBank_XeniumRecovery;
    CHECK(isBankShown("<body>Bank to flash: <b>Recovery bank</b><br>Size: <b>256KB</b><br>Size of the file: <b>256KB</b>. Only XBlast OS can be flashed there.</body>"));

    // The TSOP, or a modchip that we don't know
    resetXbox(NO_MODCHIP, false);
    resetFlash();
    Flash_Init();
    currentFlashBank = FlashBank_NoBank;
    CHECK(isBankShown("<body>Bank to flash: <b>Active bank</b><br>Size: <b>1024KB</b><br>Size of the file: <b>256KB</b>, <b>512KB</b> or <b>1024KB</b>. A smaller file is repeated to fill the bank.</body>"));
    flash.size       = X3_FLASH_SIZE; // Only the first MB can be flashed
    flash.sectorSize = 64 * 1024;
    CHECK(isBankShown("<body>Bank to flash: <b>Active bank</b><br>Size: <b>1024KB</b><br>Size of the file: <b>256KB</b>, <b>512KB</b> or <b>1024KB</b>. A smaller file is repeated to fill the bank.</body>"));
    flash.isWriteProtected = true;
    CHECK(isBankShown("<body>Bank to flash: <b>Active bank</b><br>Its size is unknown.</body>"));
    flash.isWriteProtected = false;
    currentFlashBank       = FlashBank_512Bank;
}

static void testPages(void) {
    static const char* const pages[] = {"/main.html", "/mainEEPROM.html", "/mainHDDLOCK.html", "/mainHDDLOCK.html"};
    struct fs_file           page;
    struct tcp_pcb           pcb;

    startTest("Net flash: first page, and end of the last one");
    for (WebServerOps operation = WebServerOps_BIOSFlash; operation <= WebServerOps_HDD1Lock; operation++) {
        start(operation);
        CHECK(fs_open_custom(&page, "/index.html") && strcmp(openedPage, pages[operation]) == 0);
        CHECK(fs_open_custom(&page, "/index.shtml") == 0 && fs_open_custom(&page, "/ok.html") == 0);
    }
    start(WebServerOps_NoOp);
    CHECK(fs_open_custom(&page, "/index.html") == 0);

    // The console waits until the browser has the answer
    start(WebServerOps_EEPROMFlash);
    addFile("eeprom.bin", 256);
    addEnd();
    CHECK(upload("/okEEPROM.html"));
    memset(&pcb, 0, sizeof(pcb));
    pcb.callback_arg = &first;
    tcp_active_pcbs  = &pcb;
    CHECK(webUploadIsOver() == false);
    pcb.callback_arg = NULL; // Closed by the web server, other connections don't matter
    CHECK(webUploadIsOver());
    tcp_active_pcbs = NULL;
    CHECK(webUploadIsOver());
}

void testUpload(void) {
    resetXbox(NO_MODCHIP, false);
    for (uint32_t i = 0; i < sizeof(file); i++) {
        file[i] = i * 7 + i / 256;
    }
    testSizes();
    testNames();
    testFileNames();
    testBadUploads();
    testPages();
    testShownBank();
}
