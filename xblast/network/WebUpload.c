// SPDX-License-Identifier: GPL-2.0-or-later

// Net flash: the pages of the web server, and the file that's sent with them.
// The web server of lwIP calls the httpd_post_ and fs_ functions. Was a part of its httpd.c.

#include "WebUpload.h"
#include "FlashDriver.h"
#include "FlashLowLevel.h"
#include "ModchipControl.h"
#include "WebServerOps.h"
#include "httpd.h"
#include "lwip/apps/fs.h"
#include "lwip/priv/tcp_priv.h"
#include "stdio.h"
#include "string.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/modchip/ModchipBanks.h"
#include "xblast/modchip/UserBanks.h"
#include "xblast/modchip/xblastDebug.h"
#include "xblast/settings/xblastSettings.h"
#include "xblast/settings/xblastSettingsDefs.h"
#include <stdint.h>

#define MAX_BODY_SIZE  (1024 * 1024 + 512) // The biggest BIOS and the rest of the form
#define BOUNDARY_MAX   70
#define NAME_MAX       255 // Typed, or of the file
#define HEADERS_END    "\r\n\r\n"
#define BOUNDARY_START "\r\n--"
#define BANK_MARK      "{bank}" // Where the page has the description of the bank

typedef struct {
    const char* form;
    const char* success;
    const char* failure;
} Pages;

// A field of the form
typedef struct {
    const uint8_t* headers;
    const uint8_t* content;
    uint32_t       size; // Of the content
} Field;

static uint8_t      body[MAX_BODY_SIZE];
static uint32_t     bodyLength;
static char         boundary[sizeof(BOUNDARY_START) + BOUNDARY_MAX]; // Comes before and after each field of the form
static const void*  uploader;                                        // The connection that sends the file
static bool         isAccepted;

// Returns NULL if it was cancelled
static const Pages* getPages(void) {
    static const Pages biosPages    = {"/main.html", "/ok.html", "/fail.html"};
    static const Pages eepromPages  = {"/mainEEPROM.html", "/okEEPROM.html", "/failEEPROM.html"};
    static const Pages hddLockPages = {"/mainHDDLOCK.html", "/okHDDLOCK.html", "/failHDDLOCK.html"};

    switch (currentWebServerOp) {
    case WebServerOps_BIOSFlash:
        return &biosPages;
    case WebServerOps_EEPROMFlash:
        return &eepromPages;
    case WebServerOps_HDD0Lock:
    case WebServerOps_HDD1Lock:
        return &hddLockPages;
    default:
        return NULL;
    }
}

void webUploadReset(void) {
    uploader   = NULL;
    isAccepted = false;
}

bool webUploadIsOver(void) {
    if (isAccepted == false) {
        return false;
    }
    // The web server takes its data back from the connection when it closes it.
    for (const struct tcp_pcb* pcb = tcp_active_pcbs; pcb != NULL; pcb = pcb->next) {
        if (pcb->callback_arg == uploader) {
            return false;
        }
    }
    return true;
}

void fs_close_custom(struct fs_file* file) {
}

// The whole page is there since it was opened
int fs_read_custom(struct fs_file* file, char* buffer, int count) {
    return FS_READ_EOF;
}

// Without a page, the answer is 404
static void setAnswer(char* uri, const uint16_t uriLength, const bool isSuccess) {
    const Pages* pages = getPages();

    if (pages != NULL) {
        strncpy(uri, isSuccess ? pages->success : pages->failure, uriLength - 1);
        uri[uriLength - 1] = '\0';
    }
}

// Returns NULL if it isn't there
static const uint8_t* findText(const uint8_t* start, const uint8_t* end, const char* text) {
    const uint32_t length = strlen(text);

    for (; start + length <= end; start++) {
        if (memcmp(start, text, length) == 0) {
            return start;
        }
    }
    return NULL;
}

static const char* getFlashedBankName(void) {
    if (hasUserBanks()) {
        return getModchipBankName(currentFlashBank);
    }
    if (isXBlastCompatible() && getBankName(currentFlashBank) != NULL) {
        return getBankName(currentFlashBank);
    }
    return "Active bank";
}

// 0 if it's unknown
static uint32_t getFlashedBankSize(void) {
    const uint32_t size = getModchipBankSize(currentFlashBank);

    if (size == 0 && Flash_ReadDeviceInfo()) {
        return flashDevice.type.size;
    }
    return size;
}

static void describeBank(char* text) {
    const uint32_t size = getFlashedBankSize();

    text += sprintf(text, "Bank to flash: <b>%s</b><br>", getFlashedBankName());
    if (size == 0) {
        sprintf(text, "Its size is unknown.");
        return;
    }
    text += sprintf(text, "Size: <b>%uKB</b><br>Size of the file: ", size / 1024);
    if (currentFlashBank == FlashBank_OSBank || isSystemBank(currentFlashBank)) {
        sprintf(text, "<b>256KB</b>. Only XBlast OS can be flashed there.");
    } else if (size == 256 * 1024) {
        sprintf(text, "<b>256KB</b>");
    } else if (size == 512 * 1024) {
        sprintf(text, "<b>256KB</b> or <b>512KB</b>. A smaller file is repeated to fill the bank.");
    } else {
        sprintf(text, "<b>256KB</b>, <b>512KB</b> or <b>1024KB</b>. A smaller file is repeated to fill the bank.");
    }
}

// The page itself is the same for all the banks
static void addBankToPage(struct fs_file* file) {
    static char    page[3000]; // The web server reads it later. If the page is too big, the bank isn't shown.
    const uint8_t* start = (const uint8_t*)file->data;
    const uint8_t* end   = start + file->len;
    const uint8_t* mark  = findText(start, end, BANK_MARK);
    char           description[250];

    if (mark == NULL || file->len + sizeof(description) > sizeof(page)) {
        return;
    }
    describeBank(description);
    memcpy(page, start, mark - start);
    strcpy(&page[mark - start], description);
    file->len = mark - start + strlen(description);
    mark += strlen(BANK_MARK);
    memcpy(&page[file->len], mark, end - mark);
    file->len += end - mark;
    file->index = file->len;
    file->data  = page;
}

// The first page. The web server looks for a few names, this is the one that every browser understands.
int fs_open_custom(struct fs_file* file, const char* name) {
    const Pages* pages = getPages();

    if (pages == NULL || strcmp(name, "/index.html") != 0 || fs_open(file, pages->form) != ERR_OK) {
        return false;
    }
    if (currentWebServerOp == WebServerOps_BIOSFlash) {
        addBankToPage(file);
    }
    return true;
}

static bool readBoundary(const char* headers, const uint16_t length) {
    static const char name[] = "boundary=";
    const uint8_t*    end    = (const uint8_t*)headers + length;
    const uint8_t*    value  = findText((const uint8_t*)headers, end, name);
    uint32_t          count  = 0;

    if (value == NULL) {
        return false;
    }
    value += strlen(name);
    if (value < end && *value == '"') {
        value++;
    }
    strcpy(boundary, BOUNDARY_START);
    while (value < end && count < BOUNDARY_MAX && *value > ' ' && *value != '"' && *value != ';') {
        boundary[strlen(BOUNDARY_START) + count] = *value;
        count++;
        value++;
    }
    boundary[strlen(BOUNDARY_START) + count] = '\0';
    return count > 0;
}

// header is what tells this field from the others. Returns false if it isn't there, or not entirely.
static bool findField(const char* header, Field* found) {
    const uint8_t* end   = body + bodyLength;
    const uint8_t* field = findText(body, end, boundary + strlen("\r\n")); // There is no new line before the first one

    while (field != NULL) {
        const uint8_t* content = findText(field, end, HEADERS_END);
        const uint8_t* next;

        if (content == NULL) {
            return false; // This is the end of the form
        }
        content += strlen(HEADERS_END);
        next = findText(content, end, boundary);
        if (next != NULL && findText(field, content, header) != NULL) {
            *found = (Field){field, content, next - content};
            return true;
        }
        field = next;
    }
    return false;
}

static bool isGoodSize(const uint32_t size) {
    if (currentWebServerOp == WebServerOps_BIOSFlash) {
        return size == 256 * 1024 || size == 512 * 1024 || size == 1024 * 1024;
    }
    return size == 256; // EEPROM
}

// In the settings. Returns NULL if the bank has no name there.
static char* getSavedName(void) {
    switch (currentFlashBank) {
    case FlashBank_512Bank:
        return xblastSettings.OSsettings.biosName512Bank;
    case FlashBank_256Bank:
        return xblastSettings.OSsettings.biosName256Bank;
    case FlashBank_SplitTSOP0Bank:
    case FlashBank_FullTSOPBank:
        return xblastSettings.OSsettings.biosNameTSOPFullSplit0;
    case FlashBank_SplitTSOP1Bank:
        return xblastSettings.OSsettings.biosNameTSOPSplit1;
    default:
        return NULL;
    }
}

static void copyText(char text[NAME_MAX + 1], const uint8_t* start, uint32_t length) {
    if (length > NAME_MAX) {
        length = NAME_MAX;
    }
    memcpy(text, start, length);
    text[length] = '\0';
}

// Empty if the browser didn't send it
static void readFileName(char name[NAME_MAX + 1], const Field* file) {
    static const char header[] = "; filename=\"";
    const uint8_t*    start    = findText(file->headers, file->content, header);
    const uint8_t*    end;

    name[0] = '\0';
    if (start == NULL) {
        return;
    }
    start += strlen(header);
    end = findText(start, file->content, "\"");
    if (end != NULL) {
        copyText(name, start, end - start);
    }
}

// The one that was typed, or else the name of the file. The settings have the names of some banks, the modchip the others.
static void saveBiosName(const Field* file) {
    char  name[NAME_MAX + 1] = "";
    char* bankName           = getSavedName();
    Field typed;

    if (findField("; name=\"biosname\"", &typed)) {
        copyText(name, typed.content, typed.size);
    }
    if (name[0] != '\0') {
        UserBanks_setNextName(name);
    } else {
        readFileName(name, file);
        UserBanks_setNextNameFromFile(name);
    }

    if (bankName != NULL && name[0] != '\0') {
        strncpy(bankName, UserBanks_getNextName(), SETTING_TEXT_LENGTH);
        bankName[SETTING_TEXT_LENGTH] = '\0';
    }
}

static bool acceptFile(void) {
    Field      file;
    const bool isFound = findField("; name=\"biosbin\"", &file);

    debugSPIPrint(DEBUG_LWIP, "Received %u bytes. Size of the file: %u\n", bodyLength, isFound ? file.size : 0);
    if (isFound == false || isGoodSize(file.size) == false || newPostProcessData(file.content, file.size) == false) {
        return false;
    }
    if (currentWebServerOp == WebServerOps_BIOSFlash) {
        saveBiosName(&file);
    }
    return true;
}

// A browser starts to send a form. http_request has the headers.
err_t httpd_post_begin(void* connection, const char* uri, const char* http_request, u16_t http_request_len, int content_len, char* response_uri, u16_t response_uri_len, u8_t* post_auto_wnd) {
    if (isAccepted || getPages() == NULL || content_len < 0 || content_len > MAX_BODY_SIZE || readBoundary(http_request, http_request_len) == false) {
        setAnswer(response_uri, response_uri_len, false);
        return ERR_VAL;
    }

    // If there was another one, it's forgotten. Nothing tells when a connection is lost.
    uploader   = connection;
    bodyLength = 0;
    return ERR_OK;
}

err_t httpd_post_receive_data(void* connection, struct pbuf* p) {
    const uint32_t length = p->tot_len;
    const bool     isGood = connection == uploader && isAccepted == false && length <= MAX_BODY_SIZE - bodyLength;

    if (isGood) {
        pbuf_copy_partial(p, &body[bodyLength], length, 0);
        bodyLength += length;
    }
    pbuf_free(p);
    return isGood ? ERR_OK : ERR_VAL;
}

// Everything was received, or the connection was closed
void httpd_post_finished(void* connection, char* response_uri, u16_t response_uri_len) {
    if (connection == uploader && isAccepted == false && getPages() != NULL) {
        isAccepted = acceptFile();
        if (isAccepted == false) {
            uploader = NULL;
        }
        setAnswer(response_uri, response_uri_len, isAccepted);
    } else {
        setAnswer(response_uri, response_uri_len, false);
    }
}
