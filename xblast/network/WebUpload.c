// SPDX-License-Identifier: GPL-2.0-or-later

// Net flash: the pages of the web server, and the file that's sent with them.
// The web server of lwIP calls the httpd_post_ and fs_ functions. Was a part of its httpd.c.

#include "WebUpload.h"
#include "BootLPCMod.h"
#include "WebServerOps.h"
#include "httpd.h"
#include "lwip/apps/fs.h"
#include "lwip/priv/tcp_priv.h"
#include "string.h"
#include "xblast/modchip/xblastDebug.h"
#include "xblast/settings/xblastSettingsDefs.h"
#include <stdint.h>

#define MAX_BODY_SIZE  (1024 * 1024 + 512) // The biggest BIOS and the rest of the form
#define BOUNDARY_MAX   70
#define BIOS_NAME_MAX  20
#define HEADERS_END    "\r\n\r\n"
#define BOUNDARY_START "\r\n--"

typedef struct {
    const char* form;
    const char* success;
    const char* failure;
} Pages;

static uint8_t      body[MAX_BODY_SIZE];
static uint32_t     bodyLength;
static char         boundary[sizeof(BOUNDARY_START) + BOUNDARY_MAX]; // Comes before and after each field of the form
static const void*  uploader;                                        // The connection that sends the file
static bool         isAccepted;

// Returns NULL if it was cancelled
static const Pages* getPages(void) {
    static const Pages bios    = {"/main.html", "/ok.html", "/fail.html"};
    static const Pages eeprom  = {"/mainEEPROM.html", "/okEEPROM.html", "/failEEPROM.html"};
    static const Pages hddLock = {"/mainHDDLOCK.html", "/okHDDLOCK.html", "/failHDDLOCK.html"};

    switch (currentWebServerOp) {
    case WebServerOps_BIOSFlash:
        return &bios;
    case WebServerOps_EEPROMFlash:
        return &eeprom;
    case WebServerOps_HDD0Lock:
    case WebServerOps_HDD1Lock:
        return &hddLock;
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

// The first page. The web server looks for a few names, this is the one that every browser understands.
int fs_open_custom(struct fs_file* file, const char* name) {
    const Pages* pages = getPages();

    return pages != NULL && strcmp(name, "/index.html") == 0 && fs_open(file, pages->form) == ERR_OK;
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

// header is what tells this field from the others. Returns NULL if it isn't there, or not entirely.
static const uint8_t* findField(const char* header, uint32_t* size) {
    const uint8_t* end   = body + bodyLength;
    const uint8_t* field = findText(body, end, boundary + strlen("\r\n")); // There is no new line before the first one

    while (field != NULL) {
        const uint8_t* content = findText(field, end, HEADERS_END);
        const uint8_t* next;

        if (content == NULL) {
            return NULL; // This is the end of the form
        }
        content += strlen(HEADERS_END);
        next = findText(content, end, boundary);
        if (next != NULL && findText(field, content, header) != NULL) {
            *size = next - content;
            return content;
        }
        field = next;
    }
    return NULL;
}

static bool isGoodSize(const uint32_t size) {
    if (currentWebServerOp == WebServerOps_BIOSFlash) {
        return size == 256 * 1024 || size == 512 * 1024 || size == 1024 * 1024;
    }
    return size == 256; // EEPROM
}

// Returns NULL if the bank has no name
static char* getBankName(void) {
    switch (currentFlashBank) {
    case FlashBank_256Bank:
        return LPCmodSettings.OSsettings.biosName256Bank;
    case FlashBank_SplitTSOP0Bank:
    case FlashBank_FullTSOPBank:
        return LPCmodSettings.OSsettings.biosNameTSOPFullSplit0;
    case FlashBank_SplitTSOP1Bank:
        return LPCmodSettings.OSsettings.biosNameTSOPSplit1;
    case FlashBank_Xenium256Bank1:
    case FlashBank_Xenium256Bank2:
    case FlashBank_Xenium256Bank3:
    case FlashBank_Xenium256Bank4:
    case FlashBank_Xenium512Bank1:
    case FlashBank_Xenium512Bank2:
    case FlashBank_Xenium1MBBank:
    case FlashBank_XeniumMain:
    case FlashBank_XeniumRecovery:
        return NULL;
    default:
        return LPCmodSettings.OSsettings.biosName512Bank;
    }
}

static void saveBiosName(void) {
    char*          bankName = getBankName();
    uint32_t       size     = 0;
    const uint8_t* name     = findField("; name=\"biosname\"", &size);

    if (name == NULL || size == 0 || bankName == NULL) {
        return; // Keep the old one
    }
    if (size > BIOS_NAME_MAX) {
        size = BIOS_NAME_MAX;
    }
    memcpy(bankName, name, size);
    bankName[size] = '\0';
}

static bool acceptFile(void) {
    uint32_t       size = 0;
    const uint8_t* file = findField("; name=\"biosbin\"", &size);

    debugSPIPrint(DEBUG_LWIP, "Received %u bytes. Size of the file: %u\n", bodyLength, size);
    if (file == NULL || isGoodSize(size) == false || newPostProcessData(file, size) == false) {
        return false;
    }
    if (currentWebServerOp == WebServerOps_BIOSFlash) {
        saveBiosName();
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
