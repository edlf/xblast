// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * FTP server for the hard drive and USB drives, on the raw API of lwIP.
 *
 * The callbacks of lwIP only store what happened. ftpServerPoll() does the rest, a bit of each transfer at a time, so
 * several clients can be served at once.
 */

#include "FtpServer.h"
#include "FtpFiles.h"
#include "lwip/priv/tcp_priv.h"
#include "lwip/sys.h"
#include "lwip/tcp.h"
#include "sortHelpers.h"
#include "string.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

#define FTP_PORT          21
#define INPUT_SIZE        1024  // Commands that weren't executed yet
#define BUFFER_SIZE       16384 // A multiple of 512
#define LIST_LINE_MAX     (DIRENTRY_NAME_MAX + 80)
#define MAX_FAILED_LOGINS 3
#define MAX_CLOSED        32 // Connections lwIP remembers

#define IDLE_TIMEOUT_MS           (5 * 60 * 1000)
#define DATA_CONNECT_TIMEOUT_MS   (30 * 1000)
#define TRANSFER_STALL_TIMEOUT_MS (60 * 1000)
#define LOST_UPLOAD_TIMEOUT_MS    (15 * 1000) // When the same client is back

// lwIP never gives us more than its receive window before tcp_recved()
#if BUFFER_SIZE < TCP_WND
#error "BUFFER_SIZE is too small"
#endif

typedef enum {
    TRANSFER_NONE,
    TRANSFER_LIST,
    TRANSFER_SEND,
    TRANSFER_RECEIVE,
} Transfer;

typedef enum {
    LIST_LONG,  // LIST, like ls -l
    LIST_NAMES, // NLST
    LIST_FACTS, // MLSD, for programs. The only one that has the time.
} ListFormat;

// A client that is connected
typedef struct {
    bool            isUsed;
    struct tcp_pcb* control; // NULL once the connection is lost
    bool            isControlEnded;
    char            input[INPUT_SIZE];
    uint32_t        inputLength;
    uint32_t        lastActivity;

    bool            isUserCorrect, isLoggedIn, isQuitting;
    int             failedLogins;
    char            path[FTP_PATH_MAX];
    char            renamedPath[FTP_PATH_MAX]; // From RNFR, or empty
    uint32_t        restartOffset;             // From REST

    // Data connection. The client connects to listener, or we do to the port it gave.
    struct tcp_pcb* listener;
    struct tcp_pcb* data;
    bool            isDataConnected, isDataEnded, isDataLost;
    uint16_t        clientPort; // From PORT, or 0

    Transfer        transfer;
    uint8_t         buffer[BUFFER_SIZE];
    uint32_t        bufferStart, bufferEnd;
    FtpFile         file;
    FilePosition    position; // TRANSFER_SEND
    NewFile         newFile;  // TRANSFER_RECEIVE
    DirEntry*       entries;  // TRANSFER_LIST
    int             entryCount, nextEntry;
    ListFormat      listFormat;
} Session;

static Session*        sessions; // NULL when the server isn't running
static struct tcp_pcb* server;

// Connections

static void            closeConnection(struct tcp_pcb** pcb) {
    if (*pcb == NULL) {
        return;
    }
    tcp_arg(*pcb, NULL);
    if ((*pcb)->state != LISTEN) {
        tcp_recv(*pcb, NULL);
        tcp_err(*pcb, NULL);
    }
    if (tcp_close(*pcb) != ERR_OK) {
        tcp_abort(*pcb);
    }
    *pcb = NULL;
}

__attribute__((format(printf, 2, 3))) static void reply(Session* session, const char* format, ...) {
    char    text[FTP_PATH_MAX + 200];
    va_list args;
    int     length;

    if (session->control == NULL) {
        return;
    }
    va_start(args, format);
    length = vsprintf(text, format, args); // A path at most, there's enough room
    va_end(args);
    memcpy(&text[length], "\r\n", 2);

    if (tcp_write(session->control, text, length + 2, TCP_WRITE_FLAG_COPY) != ERR_OK) {
        session->isQuitting = true; // It doesn't read our answers
        return;
    }
    tcp_output(session->control);
}

static void closeDataConnection(Session* session) {
    closeConnection(&session->listener);
    closeConnection(&session->data);
    session->isDataConnected = false;
    session->isDataEnded     = false;
    session->isDataLost      = false;
    session->clientPort      = 0;
    session->bufferStart     = 0;
    session->bufferEnd       = 0;
}

// The client can continue it later. An older file with this name may be complete: that one stays instead.
static bool keepPartialFile(Session* session) {
    const bool isContinued = session->newFile.oldSize != 0;

    if ((session->file.exists && session->file.entry.size != 0 && isContinued == false) ||
        driveAppend(&session->newFile, session->buffer, session->bufferEnd) == false || session->newFile.size == session->newFile.oldSize) {
        return false;
    }
    return driveFinishFile(&session->newFile);
}

// message is NULL if the client is gone
static void endTransfer(Session* session, const char* message) {
    if (session->newFile.drive != NULL && keepPartialFile(session) == false) {
        driveCancelFile(&session->newFile);
    }
    free(session->entries);
    session->entries  = NULL;
    session->transfer = TRANSFER_NONE;
    closeDataConnection(session);
    session->lastActivity = sys_now();
    if (message != NULL) {
        reply(session, "%s", message);
    }
}

// Adds it to an answer, most clients show those. Nothing if it isn't known yet.
static void addFreeSpace(char* text, const Drive* drive) {
    uint64_t size;

    if (drive != NULL && ftpGetFreeSpace(drive, &size)) {
        sprintf(&text[strlen(text)], " %u MB free.", (uint32_t)(size >> 20));
    }
}

static void finishTransfer(Session* session) {
    char text[40] = "226 Done.";

    addFreeSpace(text, session->file.drive);
    endTransfer(session, text);
}

static void closeSession(Session* session) {
    endTransfer(session, NULL);
    closeConnection(&session->control);
    memset(session, 0, sizeof(*session));
}

// Callbacks of lwIP

static void onControlLost(void* arg, err_t error) {
    Session* session        = arg;

    session->control        = NULL; // Already freed
    session->isControlEnded = true;
}

static err_t onControlReceived(void* arg, struct tcp_pcb* pcb, struct pbuf* p, err_t error) {
    Session* session = arg;

    if (p == NULL || p->tot_len > INPUT_SIZE - session->inputLength) {
        session->isControlEnded = true; // Or it sends too much without waiting for the answers
    } else {
        pbuf_copy_partial(p, &session->input[session->inputLength], p->tot_len, 0);
        session->inputLength += p->tot_len;
    }
    if (p != NULL) {
        tcp_recved(pcb, p->tot_len);
        pbuf_free(p);
    }
    return ERR_OK;
}

static err_t onClientConnected(void* arg, struct tcp_pcb* pcb, err_t error) {
    static const char full[]  = "421 Too many connections.\r\n";
    Session*          session = NULL;

    if (error != ERR_OK || pcb == NULL || sessions == NULL) {
        return ERR_VAL;
    }
    for (int i = 0; i < FTP_MAX_SESSIONS && session == NULL; i++) {
        if (sessions[i].isUsed == false) {
            session = &sessions[i];
        }
    }
    if (session == NULL) {
        tcp_write(pcb, full, sizeof(full) - 1, TCP_WRITE_FLAG_COPY);
        tcp_close(pcb);
        return ERR_OK;
    }

    memset(session, 0, sizeof(*session));
    session->isUsed       = true;
    session->control      = pcb;
    session->lastActivity = sys_now();
    strcpy(session->path, "/");
    tcp_arg(pcb, session);
    tcp_recv(pcb, onControlReceived);
    tcp_err(pcb, onControlLost);
    tcp_nagle_disable(pcb);
    reply(session, "220 XBlast OS FTP server.");
    return ERR_OK;
}

static void onDataLost(void* arg, err_t error) {
    Session* session    = arg;

    session->data       = NULL; // Already freed
    session->isDataLost = true;
}

static err_t onDataReceived(void* arg, struct tcp_pcb* pcb, struct pbuf* p, err_t error) {
    Session* session = arg;

    if (p == NULL) {
        session->isDataEnded = true;
        return ERR_OK;
    }
    if (session->transfer == TRANSFER_LIST || session->transfer == TRANSFER_SEND) {
        tcp_recved(pcb, p->tot_len); // Nothing should come
    } else if (p->tot_len > BUFFER_SIZE - session->bufferEnd) {
        return ERR_MEM; // lwIP tries again later
    } else {
        pbuf_copy_partial(p, &session->buffer[session->bufferEnd], p->tot_len, 0);
        session->bufferEnd += p->tot_len;
    }
    pbuf_free(p);
    return ERR_OK;
}

static void setDataCallbacks(Session* session, struct tcp_pcb* pcb) {
    session->data = pcb;
    tcp_arg(pcb, session);
    tcp_recv(pcb, onDataReceived);
    tcp_err(pcb, onDataLost);
    tcp_nagle_disable(pcb);
}

// The client connected to the port that PASV gave
static err_t onDataAccepted(void* arg, struct tcp_pcb* pcb, err_t error) {
    Session* session = arg;

    if (error != ERR_OK || pcb == NULL) {
        return ERR_VAL;
    }
    if (session == NULL || session->data != NULL || session->control == NULL || ip_addr_eq(&pcb->remote_ip, &session->control->remote_ip) == 0) {
        tcp_abort(pcb); // Someone else
        return ERR_ABRT;
    }
    setDataCallbacks(session, pcb);
    session->isDataConnected = true;
    return ERR_OK;
}

// We connected to the port that PORT gave
static err_t onDataConnected(void* arg, struct tcp_pcb* pcb, err_t error) {
    ((Session*)arg)->isDataConnected = true;
    return ERR_OK;
}

// Transfers

// Commands of one client must not break what another one is doing. Returns true if the file is being sent or received.
static bool isInUse(const FtpFile* file, const bool onlyReceived) {
    for (int i = 0; i < FTP_MAX_SESSIONS; i++) {
        const Session* other = &sessions[i];

        if ((other->transfer == TRANSFER_RECEIVE || (other->transfer == TRANSFER_SEND && onlyReceived == false)) &&
            other->file.drive == file->drive && other->file.folder.start == file->folder.start && ftpIsSameName(other->file.name, file->name)) {
            return true;
        }
    }
    return false;
}

// A new file isn't in its folder until the transfer ends, so the folder looks empty.
static bool isReceivingInto(const FtpFile* folder) {
    for (int i = 0; i < FTP_MAX_SESSIONS; i++) {
        if (sessions[i].transfer == TRANSFER_RECEIVE && sessions[i].file.drive == folder->drive &&
            sessions[i].file.folder.start == folder->entry.start) {
            return true;
        }
    }
    return false;
}

static bool hasDataConnection(Session* session) {
    if (session->listener == NULL && session->data == NULL && session->clientPort == 0) {
        reply(session, "425 Use PASV or PORT first.");
        return false;
    }
    return true;
}

// After everything else was checked. session->file and what the transfer needs are set.
static void startTransfer(Session* session, const Transfer transfer) {
    session->transfer = transfer;
    if (transfer != TRANSFER_RECEIVE) {
        session->bufferStart = 0;
        session->bufferEnd   = 0;
    }

    if (session->clientPort != 0) {
        struct tcp_pcb* pcb = tcp_new();

        if (pcb == NULL) {
            endTransfer(session, "425 Not enough memory.");
            return;
        }
        setDataCallbacks(session, pcb);
        if (tcp_connect(pcb, &session->control->remote_ip, session->clientPort, onDataConnected) != ERR_OK) {
            endTransfer(session, "425 Unable to connect.");
            return;
        }
    }
    reply(session, "150 Ready.");
}

// Dates. The Xbox stores them as UTC, which is also what FTP uses.

static uint32_t getMonth(const DirEntry* entry) {
    return entry->date >> 5 & 0xf;
}

// Drives don't have one
static bool hasDate(const DirEntry* entry) {
    return getMonth(entry) >= 1 && getMonth(entry) <= 12 && (entry->date & 0x1f) != 0;
}

// YYYYMMDDHHMMSS
static uint32_t addDate(char* text, const DirEntry* entry) {
    return sprintf(text, "%04u%02u%02u%02u%02u%02u", 2000 + (entry->date >> 9), getMonth(entry), entry->date & 0x1f, entry->time >> 11,
                   entry->time >> 5 & 0x3f, (entry->time & 0x1f) * 2);
}

static bool readNumber(const char* digits, const int count, const uint32_t min, const uint32_t max, uint32_t* number) {
    *number = 0;
    for (int i = 0; i < count; i++) {
        if (isdigit(digits[i]) == false) {
            return false;
        }
        *number = *number * 10 + digits[i] - '0';
    }
    return *number >= min && *number <= max;
}

// The other way around
static bool readDate(const char* text, uint16_t* date, uint16_t* time) {
    uint32_t year, month, day, hours, minutes, seconds;

    if (strlen(text) < 14 || readNumber(text, 4, 2000, 2127, &year) == false || readNumber(&text[4], 2, 1, 12, &month) == false ||
        readNumber(&text[6], 2, 1, 31, &day) == false || readNumber(&text[8], 2, 0, 23, &hours) == false ||
        readNumber(&text[10], 2, 0, 59, &minutes) == false || readNumber(&text[12], 2, 0, 59, &seconds) == false) {
        return false;
    }
    *date = (year - 2000) << 9 | month << 5 | day;
    *time = hours << 11 | minutes << 5 | seconds / 2;
    return true;
}

static uint32_t addListLine(char* line, const DirEntry* entry, const ListFormat format) {
    static const char* const months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    uint32_t                 length;

    switch (format) {
    case LIST_NAMES:
        return sprintf(line, "%s\r\n", entry->name);
    case LIST_FACTS:
        length = sprintf(line, "type=%s;", entry->isDirectory ? "dir" : "file");
        if (entry->isDirectory == false) {
            length += sprintf(&line[length], "size=%u;", entry->size);
        }
        if (hasDate(entry)) {
            length += sprintf(&line[length], "modify=");
            length += addDate(&line[length], entry);
            length += sprintf(&line[length], ";");
        }
        return length + sprintf(&line[length], " %s\r\n", entry->name);
    default:
        length = sprintf(line, "%s 1 xbox xbox %u ", entry->isDirectory ? "drwxr-xr-x" : "-rw-r--r--", entry->isDirectory ? 0 : entry->size);
        if (hasDate(entry)) {
            length += sprintf(&line[length], "%s %02u %u", months[getMonth(entry) - 1], entry->date & 0x1f, 2000 + (entry->date >> 9));
        } else {
            length += sprintf(&line[length], "Jan 01 2000");
        }
        return length + sprintf(&line[length], " %s\r\n", entry->name);
    }
}

// Gets more to send. Leaves the buffer empty at the end.
static bool fillBuffer(Session* session) {
    session->bufferStart = 0;
    session->bufferEnd   = 0;

    if (session->transfer == TRANSFER_LIST) {
        while (session->nextEntry < session->entryCount && session->bufferEnd + LIST_LINE_MAX <= BUFFER_SIZE) {
            char* line = (char*)&session->buffer[session->bufferEnd];

            session->bufferEnd += addListLine(line, &session->entries[session->nextEntry++], session->listFormat);
        }
        return true;
    }

    session->bufferEnd = session->file.entry.size - session->position.offset;
    if (session->bufferEnd > BUFFER_SIZE) {
        session->bufferEnd = BUFFER_SIZE;
    }
    return session->bufferEnd == 0 ||
           driveReadNext(session->file.drive, &session->file.entry, &session->position, session->buffer, session->bufferEnd);
}

static void sendMore(Session* session) {
    while (true) {
        uint32_t length;

        if (session->bufferStart == session->bufferEnd) {
            if (fillBuffer(session) == false) {
                tcp_abort(session->data); // The client must not think that it's complete. Calls onDataLost().
                endTransfer(session, "451 Unable to read this file.");
                return;
            }
            if (session->bufferEnd == 0) {
                finishTransfer(session);
                return;
            }
        }

        // Not in small pieces
        length = session->bufferEnd - session->bufferStart;
        if (tcp_sndbuf(session->data) < length) {
            length = tcp_sndbuf(session->data);
            if (length < 2 * TCP_MSS) {
                break;
            }
        }
        if (tcp_write(session->data, &session->buffer[session->bufferStart], length, TCP_WRITE_FLAG_COPY) != ERR_OK) {
            break;
        }
        session->bufferStart += length;
        session->lastActivity = sys_now();
    }
    tcp_output(session->data);
}

static void receiveMore(Session* session) {
    if (session->bufferEnd != 0) {
        const uint32_t length = session->bufferEnd;

        session->bufferEnd    = 0;
        if (driveAppend(&session->newFile, session->buffer, length) == false) {
            driveCancelFile(&session->newFile);
            endTransfer(session, "452 Unable to write this file. The drive may be full.");
            return;
        }
        if (session->data != NULL) {
            tcp_recved(session->data, length);
        }
        session->lastActivity = sys_now();
    }

    if (session->isDataLost) {
        endTransfer(session, "426 Connection lost.");
    } else if (session->isDataEnded) {
        if (driveFinishFile(&session->newFile)) {
            finishTransfer(session);
        } else {
            endTransfer(session, "452 Unable to write this file. The drive may be full.");
        }
    }
}

static void updateTransfer(Session* session) {
    const uint32_t idleTime = sys_now() - session->lastActivity;

    if (session->isDataConnected == false) {
        if (session->isDataLost || idleTime > DATA_CONNECT_TIMEOUT_MS) {
            endTransfer(session, "425 Unable to connect.");
        }
    } else if (idleTime > TRANSFER_STALL_TIMEOUT_MS) {
        endTransfer(session, "426 Nothing was transferred for too long.");
    } else if (session->transfer == TRANSFER_RECEIVE) {
        receiveMore(session);
    } else if (session->isDataLost) {
        endTransfer(session, "426 Connection lost.");
    } else {
        sendMore(session);
    }
}

// Commands

// Gets the full path of what a command is for, and looks for it. Tells the client if it can't be used.
static bool findPath(Session* session, const char* argument, char* path, FtpFile* file) {
    if (ftpMakePath(path, session->path, argument) == false) {
        reply(session, "550 This path is too long.");
        return false;
    }
    if (ftpFind(path, file) == false) {
        reply(session, "550 No such folder, or it can't be read.");
        return false;
    }
    return true;
}

static bool findExisting(Session* session, const char* argument, char* path, FtpFile* file) {
    if (findPath(session, argument, path, file) == false) {
        return false;
    }
    if (file->exists == false) {
        reply(session, "550 No such file or folder.");
        return false;
    }
    return true;
}

static bool isSizeFine(Session* session, const FtpFile* file) {
    if (file->exists && driveIsTooBig(file->drive, &file->entry)) {
        reply(session, "550 Files of 4GB or more can't be used.");
        return false;
    }
    return true;
}

static bool findRegularFile(Session* session, const char* argument, FtpFile* file) {
    char path[FTP_PATH_MAX];

    if (findExisting(session, argument, path, file) == false) {
        return false;
    }
    if (file->entry.isDirectory) {
        reply(session, "550 This is a folder.");
        return false;
    }
    return isSizeFine(session, file);
}

static bool isFree(Session* session, const FtpFile* file) {
    if (isInUse(file, false)) {
        reply(session, "450 This file is being transferred.");
        return false;
    }
    return true;
}

static void runUSER(Session* session, char* argument) {
    session->isLoggedIn    = false;
    session->isUserCorrect = strcmp(argument, FTP_USER) == 0;
    reply(session, "331 Password needed.");
}

// If the network was cut, nothing tells us. The client connects again to continue its file, that has to be free by then.
static void endLostUploads(const Session* session) {
    for (int i = 0; i < FTP_MAX_SESSIONS; i++) {
        Session* other = &sessions[i];

        if (other != session && other->transfer == TRANSFER_RECEIVE && other->control != NULL && session->control != NULL &&
            ip_addr_eq(&other->control->remote_ip, &session->control->remote_ip) && sys_now() - other->lastActivity > LOST_UPLOAD_TIMEOUT_MS) {
            reply(other, "421 Nothing was received for too long.");
            closeSession(other);
        }
    }
}

static void runPASS(Session* session, char* argument) {
    session->isLoggedIn = session->isUserCorrect && strcmp(argument, FTP_PASSWORD) == 0;
    if (session->isLoggedIn) {
        session->failedLogins = 0;
        endLostUploads(session);
        reply(session, "230 Logged in.");
        return;
    }
    reply(session, "530 Wrong user name or password.");
    if (++session->failedLogins == MAX_FAILED_LOGINS) {
        session->isQuitting = true;
    }
}

static void runQUIT(Session* session, char* argument) {
    reply(session, "221 Goodbye.");
    session->isQuitting = true;
}

static void runNOOP(Session* session, char* argument) {
    reply(session, "200 OK.");
}

static void runSYST(Session* session, char* argument) {
    reply(session, "215 UNIX Type: L8");
}

static void runFEAT(Session* session, char* argument) {
    reply(session, "211-Features:\r\n AVBL\r\n EPSV\r\n PASV\r\n REST STREAM\r\n SIZE\r\n MDTM\r\n MFMT\r\n MLST type*;size*;modify*;\r\n211 End");
}

// Everything is sent as it is
static void runTYPE(Session* session, char* argument) {
    const bool isKnown = strchr("AaIiLl", argument[0]) != NULL && argument[0] != '\0';

    reply(session, isKnown ? "200 OK." : "504 Unknown type.");
}

static void runMODE(Session* session, char* argument) {
    reply(session, (argument[0] | 0x20) == 's' ? "200 OK." : "504 Only S is supported.");
}

static void runSTRU(Session* session, char* argument) {
    reply(session, (argument[0] | 0x20) == 'f' ? "200 OK." : "504 Only F is supported.");
}

static void runALLO(Session* session, char* argument) {
    reply(session, "202 Not needed.");
}

static void runPWD(Session* session, char* argument) {
    reply(session, "257 \"%s\"", session->path);
}

static void runCWD(Session* session, char* argument) {
    char    path[FTP_PATH_MAX], text[40] = "250 OK.";
    FtpFile file;

    if (findExisting(session, argument, path, &file) == false) {
        return;
    }
    if (file.entry.isDirectory == false) {
        reply(session, "550 This isn't a folder.");
        return;
    }
    strcpy(session->path, path);
    addFreeSpace(text, file.drive);
    reply(session, "%s", text);
}

static void runCDUP(Session* session, char* argument) {
    char parent[] = ".."; // Not a fixed text, a command can change its argument like MFMT does

    runCWD(session, parent);
}

// Returns the port, or 0 if it fails
static uint16_t startListening(Session* session) {
    struct tcp_pcb* pcb;

    closeDataConnection(session);
    pcb = tcp_new();
    if (pcb == NULL) {
        return 0;
    }
    if (tcp_bind(pcb, &session->control->local_ip, 0) != ERR_OK || (session->listener = tcp_listen_with_backlog(pcb, 1)) == NULL) {
        tcp_abort(pcb);
        return 0;
    }
    tcp_arg(session->listener, session);
    tcp_accept(session->listener, onDataAccepted);
    return session->listener->local_port;
}

static void runPASV(Session* session, char* argument) {
    const uint16_t port = startListening(session);
    const uint8_t* ip;

    if (port == 0) {
        reply(session, "425 Not enough memory.");
        return;
    }
    ip = (const uint8_t*)&ip_2_ip4(&session->control->local_ip)->addr;
    reply(session, "227 Entering Passive Mode (%u,%u,%u,%u,%u,%u).", ip[0], ip[1], ip[2], ip[3], port >> 8, port & 0xff);
}

static void runEPSV(Session* session, char* argument) {
    uint16_t port;

    if (strlen(argument) == 3 && _strncasecmp(argument, "ALL", 3) == 0) {
        reply(session, "200 OK.");
        return;
    }
    if (argument[0] != '\0' && argument[0] != '1') {
        reply(session, "522 Only IPv4 is supported, use (1).");
        return;
    }
    port = startListening(session);
    if (port == 0) {
        reply(session, "425 Not enough memory.");
        return;
    }
    reply(session, "229 Entering Extended Passive Mode (|||%u|)", port);
}

// Only to the client itself, the server can't be used to connect to other computers.
static void runPORT(Session* session, char* argument) {
    const uint8_t* ip = (const uint8_t*)&ip_2_ip4(&session->control->remote_ip)->addr;
    uint32_t       numbers[6];
    char*          next    = argument;
    bool           isValid = true;

    for (int i = 0; i < 6 && isValid; i++) {
        isValid    = isdigit(*next);
        numbers[i] = strtoul(next, &next, 10);
        isValid    = isValid && numbers[i] <= 255 && *next == (i < 5 ? ',' : '\0') && (i >= 4 || numbers[i] == ip[i]);
        next++;
    }
    if (isValid == false || numbers[4] < 4) { // Below 1024
        reply(session, "501 Wrong address or port.");
        return;
    }
    closeDataConnection(session);
    session->clientPort = numbers[4] << 8 | numbers[5];
    reply(session, "200 OK.");
}

static void sendList(Session* session, const char* argument, const ListFormat format) {
    char    path[FTP_PATH_MAX];
    FtpFile file;

    // Options for ls, like "-la"
    while (argument[0] == '-' && format != LIST_FACTS) {
        while (*argument != '\0' && *argument != ' ') {
            argument++;
        }
        while (*argument == ' ') {
            argument++;
        }
    }

    if (findExisting(session, argument, path, &file) == false || hasDataConnection(session) == false) {
        return;
    }
    if (format == LIST_FACTS && file.entry.isDirectory == false) {
        reply(session, "501 This isn't a folder.");
        return;
    }
    if (file.entry.isDirectory) {
        session->entries = ftpReadFolder(&file, &session->entryCount);
    } else {
        session->entries    = malloc(sizeof(DirEntry));
        session->entryCount = 1;
        if (session->entries != NULL) {
            session->entries[0] = file.entry;
        }
    }
    if (session->entries == NULL) {
        reply(session, "451 Unable to read this folder.");
        return;
    }
    session->file       = file;
    session->nextEntry  = 0;
    session->listFormat = format;
    startTransfer(session, TRANSFER_LIST);
}

static void runLIST(Session* session, char* argument) {
    sendList(session, argument, LIST_LONG);
}

static void runNLST(Session* session, char* argument) {
    sendList(session, argument, LIST_NAMES);
}

static void runMLSD(Session* session, char* argument) {
    sendList(session, argument, LIST_FACTS);
}

// The same, for only one and without a data connection
static void runMLST(Session* session, char* argument) {
    char    path[FTP_PATH_MAX], line[LIST_LINE_MAX];
    FtpFile file;

    if (findExisting(session, argument, path, &file)) {
        addListLine(line, &file.entry, LIST_FACTS);
        reply(session, "250-Found:\r\n %s250 End", line);
    }
}

static void runSIZE(Session* session, char* argument) {
    FtpFile file;

    if (findRegularFile(session, argument, &file)) {
        reply(session, "213 %u", file.entry.size);
    }
}

// Free space for new files, in bytes
static void runAVBL(Session* session, char* argument) {
    char     path[FTP_PATH_MAX];
    FtpFile  file;
    uint64_t size;

    if (findExisting(session, argument, path, &file) == false) {
        return;
    }
    if (file.drive == NULL) {
        reply(session, "550 This isn't on a drive.");
    } else if (ftpGetFreeSpace(file.drive, &size) == false) {
        reply(session, "450 The free space isn't known, try again later.");
    } else if (size >= 1000000000) { // sprintf() only takes 32 bits
        reply(session, "213 %u%09u", (uint32_t)(size / 1000000000), (uint32_t)(size % 1000000000));
    } else {
        reply(session, "213 %u", (uint32_t)size);
    }
}

static void runMDTM(Session* session, char* argument) {
    char    path[FTP_PATH_MAX], date[20];
    FtpFile file;

    if (findExisting(session, argument, path, &file) == false) {
        return;
    }
    if (hasDate(&file.entry) == false) {
        reply(session, "550 This doesn't have a date.");
        return;
    }
    addDate(date, &file.entry);
    reply(session, "213 %s", date);
}

// Date and path. Clients that keep the dates send it after each file.
static void runMFMT(Session* session, char* argument) {
    char     path[FTP_PATH_MAX];
    char*    name = strchr(argument, ' ');
    uint16_t date, time;
    FtpFile  file;

    if (name == NULL || readDate(argument, &date, &time) == false) {
        reply(session, "501 Wrong date.");
        return;
    }
    if (findExisting(session, name + 1, path, &file) == false) {
        return;
    }
    if (file.isInDrive == false || driveSetDate(file.drive, &file.folder, &file.entry, date, time) == false) {
        reply(session, "550 Unable to change the date.");
        return;
    }
    argument[14] = '\0';
    reply(session, "213 Modify=%s; %s", argument, path);
}

static void runREST(Session* session, char* argument) {
    char*          end;
    const uint32_t offset = strtoul(argument, &end, 10);

    if (isdigit(argument[0]) == false || *end != '\0' || strlen(argument) > 10) {
        reply(session, "501 Wrong offset.");
        return;
    }
    session->restartOffset = offset;
    reply(session, "350 Starting at %u.", offset);
}

static void runRETR(Session* session, char* argument) {
    const uint32_t offset = session->restartOffset;
    FtpFile        file;

    session->restartOffset = 0;
    if (findRegularFile(session, argument, &file) == false || hasDataConnection(session) == false) {
        return;
    }
    if (isInUse(&file, true)) {
        reply(session, "450 This file is being replaced.");
        return;
    }
    // The drive is read by whole sectors
    if (offset > file.entry.size || driveSeek(file.drive, &file.entry, &session->position, offset & ~511) == false) {
        reply(session, "550 Unable to start there.");
        return;
    }
    session->file = file;
    startTransfer(session, TRANSFER_SEND);
    if (session->transfer == TRANSFER_SEND && offset % 512 != 0) {
        if (fillBuffer(session) == false) {
            endTransfer(session, "451 Unable to read this file.");
            return;
        }
        session->bufferStart = offset % 512;
    }
}

// At the end of the file with APPE, or after REST. Otherwise it's replaced.
static void receiveFile(Session* session, const char* argument, const bool isAppended) {
    char     path[FTP_PATH_MAX];
    FtpFile  file;
    uint32_t offset = session->restartOffset;
    bool     isStarted;

    session->restartOffset = 0;
    if (findPath(session, argument, path, &file) == false || hasDataConnection(session) == false || isFree(session, &file) == false) {
        return;
    }
    if (file.isInDrive == false || (file.exists && file.entry.isDirectory)) {
        reply(session, "553 A file can't have this name.");
        return;
    }
    if (isSizeFine(session, &file) == false) {
        return;
    }
    if (isAppended) {
        offset = file.exists ? file.entry.size : 0;
    }
    if (offset != 0 && (file.exists == false || offset != file.entry.size)) {
        reply(session, "554 A file can only be continued at its end.");
        return;
    }
    if (offset != 0) {
        isStarted = driveContinueFile(file.drive, &file.folder, &file.entry, &session->newFile);
    } else {
        isStarted = driveStartFile(file.drive, &file.folder, file.name, &session->newFile);
    }
    if (isStarted == false) {
        reply(session, "553 The drive can't be written, or can't have this name: %d characters or less, without \"*/:<>?\\|%s",
              file.drive->partition != NULL ? FATX_FILENAME_MAX : FAT_WRITE_NAME_MAX, file.drive->partition != NULL ? "+,;=" : "");
        return;
    }
    session->file = file;
    startTransfer(session, TRANSFER_RECEIVE);
}

static void runSTOR(Session* session, char* argument) {
    receiveFile(session, argument, false);
}

static void runAPPE(Session* session, char* argument) {
    receiveFile(session, argument, true);
}

static void runDELE(Session* session, char* argument) {
    FtpFile file;

    if (findRegularFile(session, argument, &file) && isFree(session, &file)) {
        reply(session, driveDelete(file.drive, &file.folder, &file.entry) ? "250 Deleted." : "550 Unable to delete this file.");
    }
}

static void runRMD(Session* session, char* argument) {
    char    path[FTP_PATH_MAX];
    FtpFile file;

    if (findExisting(session, argument, path, &file) == false) {
        return;
    }
    if (file.entry.isDirectory == false || file.isInDrive == false) {
        reply(session, "550 This isn't a folder that can be deleted.");
        return;
    }
    if (isReceivingInto(&file)) {
        reply(session, "450 A file is being transferred to this folder.");
        return;
    }
    reply(session, driveDelete(file.drive, &file.folder, &file.entry) ? "250 Deleted." : "550 Unable to delete this folder, it has to be empty.");
}

static void runMKD(Session* session, char* argument) {
    char    path[FTP_PATH_MAX];
    FtpFile file;

    if (findPath(session, argument, path, &file) == false) {
        return;
    }
    if (file.exists) {
        reply(session, "550 This already exists.");
    } else if (isFree(session, &file)) {
        if (driveMakeFolder(file.drive, &file.folder, file.name, &file.entry) == false) {
            reply(session, "550 Unable to create this folder.");
        } else {
            reply(session, "257 \"%s\" created.", path);
        }
    }
}

static void runRNFR(Session* session, char* argument) {
    char    path[FTP_PATH_MAX];
    FtpFile file;

    if (findExisting(session, argument, path, &file) == false || isFree(session, &file) == false) {
        return;
    }
    if (file.isInDrive == false) {
        reply(session, "550 This can't be renamed.");
        return;
    }
    strcpy(session->renamedPath, path);
    reply(session, "350 Send the new name.");
}

// If path is the folder, or in it. Names are the same in upper and lower case.
static bool isInside(const char* path, const char* folder) {
    const uint32_t length = strlen(folder);

    return strlen(path) >= length && _strncasecmp(path, folder, length) == 0 && (path[length] == '\0' || path[length] == '/');
}

// Files that are being received into a folder that was moved
static void updateReceivedFiles(const char* path) {
    FtpFile folder;

    if (ftpFind(path, &folder) == false || folder.exists == false || folder.entry.isDirectory == false) {
        return;
    }
    for (int i = 0; i < FTP_MAX_SESSIONS; i++) {
        Session* session = &sessions[i];

        if (session->transfer == TRANSFER_RECEIVE && session->file.drive == folder.drive && session->file.folder.start == folder.entry.start) {
            session->file.folder = folder.entry;
            driveSetFolder(&session->newFile, &folder.entry);
        }
    }
}

static void runRNTO(Session* session, char* argument) {
    char    path[FTP_PATH_MAX], oldPath[FTP_PATH_MAX];
    bool    isMoved;
    FtpFile oldFile, newFile;

    strcpy(oldPath, session->renamedPath);
    session->renamedPath[0] = '\0';
    if (oldPath[0] == '\0') {
        reply(session, "503 Send RNFR first.");
        return;
    }
    // Looks for the old one again, another client may have changed something.
    if (findExisting(session, oldPath, path, &oldFile) == false || findPath(session, argument, path, &newFile) == false ||
        isFree(session, &oldFile) == false || isFree(session, &newFile) == false) {
        return;
    }
    if (newFile.drive != oldFile.drive || newFile.isInDrive == false) {
        reply(session, "553 It can't be moved to another drive.");
        return;
    }
    isMoved = newFile.folder.start != oldFile.folder.start;
    if (isMoved && isInside(path, oldPath)) {
        reply(session, "553 A folder can't be moved into itself.");
        return;
    }
    if (driveMove(oldFile.drive, &oldFile.folder, &oldFile.entry, &newFile.folder, newFile.name)) {
        updateReceivedFiles(path);
        reply(session, isMoved ? "250 Moved." : "250 Renamed.");
    } else {
        reply(session, "553 Unable to use this name.");
    }
}

static void runABOR(Session* session, char* argument) {
    if (session->transfer != TRANSFER_NONE) {
        endTransfer(session, "426 Transfer cancelled.");
    }
    reply(session, "226 OK.");
}

static const struct {
    char name[5];
    bool needsLogin;
    void (*run)(Session* session, char* argument);
} commands[] = {
    {"USER", false, runUSER},
    {"PASS", false, runPASS},
    {"QUIT", false, runQUIT},
    {"FEAT", false, runFEAT},
    {"SYST", false, runSYST},
    {"NOOP", false, runNOOP},
    {"TYPE",  true, runTYPE},
    {"MODE",  true, runMODE},
    {"STRU",  true, runSTRU},
    {"ALLO",  true, runALLO},
    { "PWD",  true,  runPWD},
    {"XPWD",  true,  runPWD},
    { "CWD",  true,  runCWD},
    {"XCWD",  true,  runCWD},
    {"CDUP",  true, runCDUP},
    {"XCUP",  true, runCDUP},
    {"PASV",  true, runPASV},
    {"EPSV",  true, runEPSV},
    {"PORT",  true, runPORT},
    {"LIST",  true, runLIST},
    {"NLST",  true, runNLST},
    {"MLSD",  true, runMLSD},
    {"MLST",  true, runMLST},
    {"AVBL",  true, runAVBL},
    {"MDTM",  true, runMDTM},
    {"MFMT",  true, runMFMT},
    {"SIZE",  true, runSIZE},
    {"REST",  true, runREST},
    {"RETR",  true, runRETR},
    {"STOR",  true, runSTOR},
    {"APPE",  true, runAPPE},
    {"DELE",  true, runDELE},
    { "RMD",  true,  runRMD},
    {"XRMD",  true,  runRMD},
    { "MKD",  true,  runMKD},
    {"XMKD",  true,  runMKD},
    {"RNFR",  true, runRNFR},
    {"RNTO",  true, runRNTO},
    {"ABOR",  true, runABOR},
};

static void runCommand(Session* session, char* line) {
    uint32_t length = 0;
    char*    argument;

    while (line[length] != '\0' && line[length] != ' ') {
        length++;
    }
    argument = &line[length];
    if (*argument == ' ') {
        argument++; // Only one, a name can start with a space
    }

    for (int i = 0; i < sizeof(commands) / sizeof(commands[0]); i++) {
        if (strlen(commands[i].name) == length && _strncasecmp(line, commands[i].name, length) == 0) {
            if (commands[i].needsLogin && session->isLoggedIn == false) {
                reply(session, "530 Log in first.");
            } else {
                commands[i].run(session, argument);
            }
            return;
        }
    }
    reply(session, "502 Unknown command.");
}

// Takes the next line out of the input. While there's a transfer, only if it cancels it: the others have to wait.
static bool getNextLine(Session* session, char* line) {
    uint32_t start = 0, end = 0, length;

    while (end < session->inputLength && session->input[end] != '\n') {
        end++;
    }
    if (end == session->inputLength) {
        if (session->inputLength == INPUT_SIZE) {
            session->isControlEnded = true; // Will never end
        }
        return false;
    }

    // Some clients send Telnet codes before ABOR
    while (start < end && (uint8_t)session->input[start] >= 0xf0) {
        start++;
    }
    if (session->transfer != TRANSFER_NONE && (end - start < 4 || _strncasecmp(&session->input[start], "ABOR", 4) != 0)) {
        return false;
    }

    length = end - start;
    if (length > 0 && session->input[end - 1] == '\r') {
        length--;
    }
    memcpy(line, &session->input[start], length);
    line[length] = '\0';
    session->inputLength -= end + 1;
    memmove(session->input, &session->input[end + 1], session->inputLength);
    return true;
}

static void updateSession(Session* session) {
    char line[INPUT_SIZE + 1];

    if (session->listener != NULL && session->data != NULL) {
        closeConnection(&session->listener); // It's only for one connection
    }

    // Without the client, there's no way to know if a file is complete.
    if (session->transfer != TRANSFER_NONE && session->isControlEnded) {
        closeSession(session);
        return;
    }

    while (session->isQuitting == false && getNextLine(session, line)) {
        session->lastActivity = sys_now();
        runCommand(session, line);
    }
    if (session->transfer != TRANSFER_NONE) {
        updateTransfer(session);
    } else if (sys_now() - session->lastActivity > IDLE_TIMEOUT_MS) {
        reply(session, "421 Nothing was sent for too long.");
        session->isQuitting = true;
    }
    if (session->isQuitting || (session->isControlEnded && session->transfer == TRANSFER_NONE)) {
        closeSession(session);
    }
}

// Server

bool ftpServerStart(void) {
    struct tcp_pcb* pcb;

    ftpServerStop();
    sessions = calloc(FTP_MAX_SESSIONS, sizeof(Session));
    pcb      = tcp_new();
    if (sessions == NULL || pcb == NULL || tcp_bind(pcb, IP4_ADDR_ANY, FTP_PORT) != ERR_OK || (server = tcp_listen(pcb)) == NULL) {
        if (pcb != NULL) {
            tcp_abort(pcb);
        }
        ftpServerStop();
        return false;
    }
    tcp_accept(server, onClientConnected);
    ftpOpenDrives();
    return true;
}

// lwIP remembers a closed connection for two minutes. There's one for each file that was sent, that would fill the heap.
static void forgetClosedConnections(void) {
    struct tcp_pcb* next;
    int             count = 0;

    for (struct tcp_pcb* pcb = tcp_tw_pcbs; pcb != NULL; pcb = next) { // The last ones are the oldest
        next = pcb->next;
        if (++count > MAX_CLOSED) {
            tcp_abort(pcb);
        }
    }
}

// Before anything else uses them. There can already be another drive in the same place.
static void closeGoneDrives(void) {
    const Drive* drive;

    while ((drive = ftpFindGoneDrive()) != NULL) {
        for (int i = 0; i < FTP_MAX_SESSIONS; i++) {
            Session* session = &sessions[i];

            if ((session->transfer == TRANSFER_SEND || session->transfer == TRANSFER_RECEIVE) && session->file.drive == drive) {
                if (session->data != NULL) {
                    tcp_abort(session->data); // The client must not think that it's complete. Calls onDataLost().
                }
                endTransfer(session, "426 The drive was unplugged.");
            }
        }
        ftpCloseDrive(drive);
    }
}

static bool isTransferring(void) {
    for (int i = 0; i < FTP_MAX_SESSIONS; i++) {
        if (sessions[i].transfer != TRANSFER_NONE) {
            return true;
        }
    }
    return false;
}

void ftpServerPoll(void) {
    forgetClosedConnections();
    if (sessions != NULL) {
        closeGoneDrives();
    }
    for (int i = 0; sessions != NULL && i < FTP_MAX_SESSIONS; i++) {
        if (sessions[i].isUsed) {
            updateSession(&sessions[i]);
        }
    }
    if (sessions != NULL && isTransferring() == false) {
        ftpCountFreeSpace();
    }
}

void ftpServerStop(void) {
    if (sessions != NULL) {
        for (int i = 0; i < FTP_MAX_SESSIONS; i++) {
            if (sessions[i].isUsed) {
                reply(&sessions[i], "421 The server is closed.");
                closeSession(&sessions[i]);
            }
        }
    }
    closeConnection(&server);
    ftpCloseDrives();
    free(sessions);
    sessions = NULL;
}

int ftpServerGetConnections(void) {
    int count = 0;

    for (int i = 0; sessions != NULL && i < FTP_MAX_SESSIONS; i++) {
        count += sessions[i].isUsed;
    }
    return count;
}
