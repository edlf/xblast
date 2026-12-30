// SPDX-License-Identifier: GPL-2.0-or-later

#include "BootInterrupts.h"
#include "LEDMenuActions.h"
#include "drivers/usb/sys/xpad.h"
#include "fakes.h"
#include "i2c.h"
#include "iso_fs.h"
#include "lib/misc/backgroundTasks.h"
#include "lib/time/timeManagement.h"
#include "statusMessages.h"
#include "stdio.h"
#include "string.h"
#include "tests.h"
#include "xblast/modchip/ModchipControl.h"
#include <stdlib.h>

#define FILE_SIZE  1000
#define UNREADABLE 99 // Start of what the drive can't read

static char                events[200];
static uint32_t            waitedTime;     // In ms
static uint32_t            attemptsNeeded; // To read the disc
static uint32_t            attempts;
static uint32_t            steps;
static const char*         presses; // One for each step: A, B, c (the user closes the tray), or a space for none
static bool                isDiscChanged;
static volatile TRAY_STATE fakeTray;
static char                usedFile[100];

static void                addEvent(const char* event) {
    sprintf(&events[strlen(events)], "%s;", event);
}

static void writeSMC(uint8_t reg, uint8_t value) {
    CHECK(reg == SMC_REG_TRAY);
    addEvent(value == SMC_TRAY_CLOSE ? "close" : "eject");
}

static void showBusy(void) {
    addEvent("busy");
}

static void showInput(void) {
    addEvent("input");
}

static void showNormal(uint8_t color) {
    addEvent("normal");
}

static void showError(void) {
    addEvent("error");
}

static void addTime(uint32_t ms) {
    waitedTime += ms;
}

static void nextStep(void) {
    CHECK(presses[steps] != '\0');
    if (presses[steps] == '\0') { // Cancels, or it would wait forever
        presses = "B";
        steps   = 0;
    }
    fakeTray = presses[steps] == 'c' ? TRAY_CLOSING : TRAY_OPEN_OR_OPENING;
    steps++;
}

bool isButtonPressed(uint8_t button) {
    const char key = steps > 0 ? presses[steps - 1] : ' ';

    return (button == TRIGGER_XPAD_KEY_A && key == 'A') || (button == TRIGGER_XPAD_KEY_B && key == 'B');
}

bool isStatePressed(uint8_t state) {
    return false;
}

static bool openFakeDisc(const int driveId, ISODisc* disc) {
    CHECK(driveId == 1);
    memset(disc, 0, sizeof(*disc));
    disc->root.isDirectory = true;
    attempts++;
    return attempts >= attemptsNeeded;
}

static bool isSameFakeDisc(const ISODisc* disc) {
    return isDiscChanged == false;
}

static int readFakeFolder(const ISODisc* disc, const DirEntry* folder, DirEntry* entries, int maxEntries) {
    static const DirEntry root[] = {
        {.name = "small.txt", .size = 5},
        {.name = "z.bin", .size = FILE_SIZE},
        {.name = "scratched.bin", .size = FILE_SIZE, .start = UNREADABLE},
        {.name = "folder", .isDirectory = true, .start = 1},
        {.name = "bad folder", .isDirectory = true, .start = UNREADABLE},
        {.name = "empty", .isDirectory = true, .start = 2}
    };
    static const DirEntry inner[] = {
        {.name = "a.bin", .size = FILE_SIZE}
    };

    if (folder->start == UNREADABLE) {
        return -1;
    }
    if (folder->start == 2) {
        return 0;
    }
    memcpy(entries, folder->start == 1 ? inner : root, folder->start == 1 ? sizeof(inner) : sizeof(root));
    return folder->start == 1 ? 1 : 6;
}

static bool readFakeFile(const ISODisc* disc, const DirEntry* file, uint8_t* buffer) {
    memset(buffer, 0x5A, file->size);
    return file->start != UNREADABLE;
}

// The code to test. The makefile hides everything defined here from the other tests.
#define trayState          fakeTray
#define smcWrite           writeSMC
#define busyLED            showBusy
#define inputLED           showInput
#define initialSetLED      showNormal
#define printErrorMark     showError
#define wait_ms            addTime
#define runBackgroundTasks nextStep
#define ISOOpenDisc        openFakeDisc
#define ISOIsSameDisc      isSameFakeDisc
#define ISOReadDir         readFakeFolder
#define ISOReadFile        readFakeFile
#include "xblast/menu/misc/FileBrowser.c"

static bool isRightSize(uint32_t size) {
    return size == FILE_SIZE;
}

static void useFile(uint8_t* buffer, uint32_t size, const char* name) {
    CHECK(size == FILE_SIZE && buffer[0] == 0x5A && buffer[size - 1] == 0x5A);
    strcpy(usedFile, name);
    free(buffer);
}

// Selects the file. Returns true if that used it.
static bool browse(const char* path, uint32_t neededAttempts, const char* pressed) {
    static const FileBrowserType browser = {.title = "Test", .emptyText = "Nothing", .isMatchingSize = isRightSize, .useFile = useFile};

    events[0]                            = '\0';
    usedFile[0]                          = '\0';
    waitedTime                           = 0;
    attempts                             = 0;
    steps                                = 0;
    attemptsNeeded                       = neededAttempts;
    presses                              = pressed;
    startSelect(path);
    browseCDFiles(&browser, 1);
    return endSelect() && usedFile[0] != '\0';
}

static void testDisc(void) {
    startTest("CD: files and folders");
    CHECK(browse("z.bin", 1, "") && strcmp(usedFile, "z.bin") == 0 && strcmp(events, "busy;close;normal;") == 0);
    CHECK(strcmp(menusShown, "<CD:\\>[bad folder];[empty];[folder];scratched.bin;z.bin;") == 0);
    CHECK(browse("[folder]|a.bin", 1, "") && strcmp(usedFile, "a.bin") == 0 && contains(menusShown, "<CD:\\folder>a.bin;"));

    CHECK(browse("[empty]", 1, "") == false && contains(menusShown, "<CD:\\empty>Nothing;"));
    CHECK(browse("[bad folder]", 1, "") == false && contains(screen, "Unable to read this folder."));
    CHECK(browse("scratched.bin", 1, "") == false && contains(screen, "Unable to read this file."));
    isDiscChanged = true;
    CHECK(browse("", 1, "") == false && contains(screen, "Disc changed or unreadable.") && menusShown[0] == '\0');
    isDiscChanged = false;
}

static void testWaiting(void) {
    startTest("CD: waiting for a disc");
    CHECK(browse("z.bin", 16, "") && waitedTime == 15 * 250 && contains(screen, "insert") == false);

    // Not in time, the tray opens
    CHECK(browse("z.bin", 17, "  A") && strcmp(events, "busy;close;eject;input;close;busy;normal;") == 0);
    CHECK(waitedTime == 16 * 250 + 1000 + 2 * 10 + 500 && contains(screen, "Please insert a data disc"));
    CHECK(browse("z.bin", 16 + 48, " c") && strcmp(events, "busy;close;eject;input;busy;normal;") == 0);
    CHECK(browse("", 16 + 49, "A") == false && strcmp(events, "busy;close;eject;input;close;busy;error;normal;") == 0);
    CHECK(contains(screen, "No readable data disc found.") && menusShown[0] == '\0');

    CHECK(browse("", 17, "  B") == false && strcmp(events, "busy;close;eject;input;close;normal;") == 0);
    CHECK(attempts == 16 && contains(screen, "No readable") == false && menusShown[0] == '\0');
}

void testDiscBrowser(void) {
    resetXbox(NO_MODCHIP, false);
    testDisc();
    testWaiting();
}
