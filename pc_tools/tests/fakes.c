// SPDX-License-Identifier: GPL-2.0-or-later

#include "fakes.h"
#include "BootEEPROM.h"
#include "BootFATX.h"
#include "BootIde.h"
#include "BootInterrupts.h"
#include "BootVideo.h"
#include "ModchipRegisters.h"
#include "ToolsMenuActions.h"
#include "boot.h"
#include "drivers/usb/core/usb.h"
#include "drivers/usb/sys/xpad.h"
#include "encoder.h"
#include "host.h"
#include "i2c.h"
#include "lib/misc/threads.h"
#include "string.h"
#include "tests.h"
#include "video.h"
#include "xblast/menu/misc/OnScreenKeyboard.h"
#include "xblast/menu/misc/ProgressBar.h"
#include "xblast/menu/misc/ScrollBar.h"
#include "xblast/modchip/BootLCD.h"
#include "xblast/modchip/ModchipControl.h"
#include "xblast/settings/xblastSettings.h"
#include "xblast/settings/xblastSettingsChangeTracker.h"
#include "xblast/settings/xblastSettingsDefs.h"
#include "xblast/settings/xblastSettingsImportExport.h"

int               vsprintf(char* buf, const char* fmt, va_list args);

FakeXbox          xbox;
char              screen[16384];
char              menusShown[16384];
uint8_t           lastScript[65536];
uint32_t          lastScriptSize;
uint32_t          lastFlashedSize;
bool              isFlashingAllowed;
const char*       typedText;
const char*       buttons;
static uint32_t   loopsWithoutButton;
char              editedText[64];

// From Boot.c
uint8_t           avPack;
uint8_t*          videosavepage;
volatile uint32_t msCount;

void (*onMenu)(TEXTMENU* menu);

static char        selectPath[200];
static const char* nextSelect;
static bool        selectFailed;

void               resetXbox(uint16_t modchip, bool isXBE) {
    memset(&xbox, 0, sizeof(xbox));
    xbox.revision     = XboxMotherboardRevision_1_1;
    xbox.canSplitTSOP = true;
    xbox.fanSpeed     = 20;
    xbox.writesLeft   = -1;
    onMenu            = NULL;
    typedText         = NULL;
    buttons           = NULL;
    loopTime          = 0;
    lastScriptSize    = 0;
    lastFlashedSize   = 0;
    isFlashingAllowed = false;
    clearScreen();

    setModchip(modchip, false);
    start_mode = isXBE ? XBE : ROM;

    memset(driveInfo, 0, 2 * sizeof(DriveInfo));
    driveInfo[0].exists      = true;
    driveInfo[0].sectorCount = SECTOR_EXTEND;
    hostNewDisk();

    populateSettingsStructWithDefault(&xblastSettings);
    memcpy(&xblastSettings.bakeeprom, getRecoveryImage(), sizeof(EEPROMDATA));
    memset(xblastSettings.flashScript.scriptData, 0, sizeof(xblastSettings.flashScript.scriptData));
    memcpy(&savedSettings, &xblastSettings, sizeof(xblastSettings));
    settingsTrackerInit();

    memcpy(&eeprom, getRecoveryImage(), sizeof(EEPROMDATA));
    updateUserChecksum(&eeprom);
    memcpy(&origEeprom, &eeprom, sizeof(EEPROMDATA));
    clearEEPROMChanges(&eepromChangeList);
}

// Only visible to the tests, see the makefile
extern uint16_t modchipId;
extern bool     isPreEditionFound;

void            setModchip(uint16_t id, bool isPreEdition) {
    modchipId         = id;
    isPreEditionFound = isPreEdition;
}

// Nothing else answers on the SMBus, like the EEPROM of an Xecuter 3
int i2cReadByte(uint8_t address, uint8_t offset) {
    return ERR_I2C_ERROR_BUS;
}

void formatDisk(void) {
    FATXFormatDriveC(0, false);
    FATXFormatDriveE(0, false);
}

void clearScreen(void) {
    screen[0]     = '\0';
    menusShown[0] = '\0';
}

bool contains(const char* text, const char* what) {
    return strstr(text, what) != NULL;
}

static void append(char* text, uint32_t size, const char* added) {
    const uint32_t length = strlen(text);

    if (length + strlen(added) < size) {
        strcpy(&text[length], added);
    }
}

// Menus

void startSelect(const char* path) {
    clearScreen();
    strcpy(selectPath, path);
    nextSelect   = selectPath;
    selectFailed = false;
}

bool endSelect(void) {
    const bool allSelected = nextSelect != NULL && *nextSelect == '\0' && selectFailed == false;

    nextSelect             = NULL;
    return allSelected;
}

static bool isNextSelect(const char* caption) {
    const uint32_t length = strlen(caption);

    return strncmp(nextSelect, caption, length) == 0 && (nextSelect[length] == '|' || nextSelect[length] == '\0');
}

void __wrap_TextMenu(TEXTMENU* menu, TEXTMENUITEM* selectedItem) {
    TEXTMENUITEM* found = NULL;

    append(menusShown, sizeof(menusShown), "<");
    append(menusShown, sizeof(menusShown), menu->caption);
    append(menusShown, sizeof(menusShown), ">");
    for (TEXTMENUITEM* item = menu->firstMenuItem; item != NULL; item = item->nextMenuItem) {
        append(menusShown, sizeof(menusShown), item->caption);
        append(menusShown, sizeof(menusShown), ";");
        if (nextSelect != NULL && *nextSelect != '\0' && isNextSelect(item->caption)) {
            found = item;
        }
    }

    if (onMenu != NULL) {
        onMenu(menu);
    } else if (nextSelect != NULL && *nextSelect != '\0') {
        if (found == NULL || found->action == NULL) {
            print("  No \"%s\" in \"%s\"\n", nextSelect, menu->caption);
            selectFailed = true;
            return;
        }
        nextSelect += strlen(found->caption);
        if (*nextSelect == '|') {
            nextSelect++;
        }
        found->action(found->actionData);
    }
}

// Memory

#define MAX_ALLOCATION (5 * 1024 * 1024) // Of the firmware

uint32_t    failingAllocation;

void*       __real_malloc(size_t size);
void*       __real_calloc(size_t count, size_t size);

static bool isRefused(size_t count, size_t size) {
    if (size != 0 && count > MAX_ALLOCATION / size) {
        return true;
    }
    if (failingAllocation == 0) {
        return false;
    }
    failingAllocation--;
    return failingAllocation == 0;
}

void* __wrap_malloc(size_t size) {
    return isRefused(1, size) ? NULL : __real_malloc(size);
}

void* __wrap_calloc(size_t count, size_t size) {
    return isRefused(count, size) ? NULL : __real_calloc(count, size);
}

// Screen and controller

volatile uint32_t  textColor;
volatile uint32_t  textX, textY, textLeftMargin;
volatile VideoMode vmode = {.width = 640, .height = 480};

const char*        watchedText;
uint32_t           watchedLeft, watchedTop, watchedColor;

static void        printText(const char* text) {
    if (watchedText != NULL && strstr(text, watchedText) != NULL) {
        watchedLeft  = textX;
        watchedTop   = textY;
        watchedColor = textColor;
    }
    append(screen, sizeof(screen), text);
    for (const char* line = text; (line = strchr(line, '\n')) != NULL; line++) {
        textX = vmode.xmargin + textLeftMargin;
        textY += text[0] == '\2' ? 32 : 16; // Big or small characters
    }
}

int __wrap_printk(const char* format, ...) {
    char    text[1024];
    va_list args;

    va_start(args, format);
    vsprintf(text, format, args);
    va_end(args);
    printText(text);
    return 0;
}

bool __wrap_ConfirmDialog(const char* title) {
    CHECK(strlen(title) < 300);
    append(screen, sizeof(screen), title);
    return isDialogRefused == false;
}

bool __wrap_ConfirmDialogOnce(const char* title) {
    return __wrap_ConfirmDialog(title);
}

bool OnScreenKeyboard(char* string, uint8_t maxLength, uint8_t line, uint8_t kbType) {
    CHECK(strlen(string) <= maxLength && maxLength <= KEYBOARD_MAX_LENGTH);
    strcpy(editedText, string);
    if (typedText == NULL) {
        return false;
    }
    CHECK(strlen(typedText) <= maxLength);
    strcpy(string, typedText);
    return true;
}

struct xpad_data XPAD_current;

bool             isStatePressed(uint8_t state) {
    if (buttons != NULL && *buttons == 'S' && state == XPAD_STATE_START) {
        buttons++;
        loopsWithoutButton = 0;
        return true;
    }
    return buttons != NULL && *buttons == '\0' && state == XPAD_STATE_BACK;
}

uint32_t loopsBeforeButtons;

bool     isButtonPressed(uint8_t button) {
    static const char names[] = "ABXYKWudlr?><^vhe";

    if (loopsBeforeButtons > 0) {
        return false;
    }

    if (buttons == NULL) {
        return true;
    }
    if (*buttons == '\0' || *buttons != names[button]) {
        return false;
    }
    buttons++;
    loopsWithoutButton = 0;
    return true;
}

bool isButtonPressedOrRepeated(uint8_t button) {
    return isButtonPressed(button);
}

bool areButtonsHeld;

bool isButtonRepeated(void) {
    return areButtonsHeld;
}

void stopButtonRepeat(void) {
}

void initVideo(void) {
}

void keepScreenOn(void) {
}

uint32_t buttonsIgnored;

void     ignorePressedButtons(void) {
    buttonsIgnored++;
}

bool isScreenSaverShown(void) {
    return false;
}

void wait_ms(uint32_t ms) {
}

char     progressBar[100][8];
uint32_t loopTime;
uint32_t runningTransfers;
void (*onLoop)(void);

void runBackgroundTasks(void) {
    if (loopsBeforeButtons > 0) {
        loopsBeforeButtons--;
    }
    if (loopTime != 0) {
        usb_wait(loopTime, NULL);
    }
    if (onLoop != NULL) {
        onLoop();
    }
    if (buttons != NULL && ++loopsWithoutButton > 1000000) {
        print("  Nothing uses \"%s\"\n", buttons);
        CHECK(false);
        buttons            = "";
        loopsWithoutButton = 0;
    }
}

// Debug builds
void printTextSPI(const char* functionName, const char* buffer, ...) {
}

// The same half of the TSOP stays visible
void driveTSOPBank(FlashBank bank) {
}

void setTSOPBootBank(FlashBank bank) {
}

// GenPurposeIOs is already right
void readModchipPins(void) {
}

void BootVideoClearScreen(int start, int end) {
    textLeftMargin = PAGE_MARGIN;
    textX          = vmode.xmargin + textLeftMargin;
    textY          = vmode.ymargin;
}

Rectangle scrollThumb;
uint32_t  scrollBarsDrawn;

void      BootVideoFillRectangle(uint32_t left, uint32_t top, uint32_t width, uint32_t height, uint32_t color) {
    CHECK(left + width <= vmode.width && top + height <= vmode.height);
    if (width == SCROLL_BAR_WIDTH && color == getTheme()->dimText) {
        scrollThumb = (Rectangle){left, top, width, height};
        scrollBarsDrawn++;
    }
}

void BootVideoChunkedPrint(const char* text) {
    printText(text);
}

uint32_t BootVideoGetStringTotalWidth(const char* text) {
    return strlen(text) * 8;
}

void dots(void) {
    append(screen, sizeof(screen), "... ");
}

void printSuccessMark(void) {
    append(screen, sizeof(screen), "[ ok ]\n");
}

void printWarningMark(void) {
    append(screen, sizeof(screen), "[ !! ]\n");
}

uint32_t errorsShown;
char     lastError[200];

void     stopWithError(const char* format, const char* text) {
    errorsShown++;
    sprintf(lastError, format, text);
}

void printErrorMark(void) {
}

void busyLED(void) {
}

void DisplayProgressBar(int current, int max, uint32_t color) {
    DisplayTwoColorProgressBar(0, current, max, color, color);
}

void DisplayTwoColorProgressBar(int done, int current, int max, uint32_t doneColor, uint32_t color) {
    for (int i = 0; i < current * 100 / max; i++) {
        const uint32_t drawn  = i < done * 100 / max ? doneColor : color;
        const char     letter = drawn == 0xFFFFFF00 ? 'y' : drawn == 0xFF00FF00 ? 'g'
                                                        : drawn == 0xFFFF00FF   ? 'p'
                                                        : drawn == 0xFF3080FF   ? 'b'
                                                                                : '?';
        const int      length = strlen(progressBar[i]);

        if ((length == 0 || progressBar[i][length - 1] != letter) && length < sizeof(progressBar[i]) - 1) {
            progressBar[i][length] = letter;
        }
    }
}

void initialSetLED(uint8_t color) {
}

LCDState xLCD; // Disabled

void     reloadLCDSettings(void) {
}

// Drive

DriveInfo driveInfo[2];

uint32_t  fakeTime;

uint32_t  getMS(void) {
    return fakeTime;
}

uint32_t getElapsedTimeSince(uint32_t start) {
    return fakeTime - start;
}

// 5.1 MB/s
volatile bool isPowerButtonPressed;

// Like the interrupt, in the middle of a command
static void   countCommand(void) {
    if (isPowerButtonPressed) {
        xbox.commandsAfterPower++;
    } else if (xbox.commandsBeforePower != 0 && --xbox.commandsBeforePower == 0) {
        isPowerButtonPressed = true;
    }
}

int BootIdeReadSector(const int drive, void* buffer, const uint64_t sector, int offset, int size) {
    countCommand();
    static uint32_t reads;

    xbox.readCount++;
    if (++reads % 10 == 0) {
        fakeTime++;
    }
    return xbox.diskFails || (xbox.badSector != 0 && sector == xbox.badSector) || hostReadDisk(sector * 512 + offset, buffer, size) == false;
}

int BootIdeReadSectorPIO(const int drive, void* buffer, const uint64_t sector, int offset, int size) {
    return BootIdeReadSector(drive, buffer, sector, offset, size);
}

int BootIdeReadMultiple(const int drive, void* buffer, const uint64_t sector, const uint32_t count) {
    const uint32_t readCount = xbox.readCount;

    for (uint32_t i = 0; i < count; i++) {
        if (BootIdeReadSector(drive, (uint8_t*)buffer + i * 512, sector + i, 0, 512)) {
            printk("Unable to read sector %u\n", (uint32_t)(sector + i));
            return 1;
        }
    }
    xbox.readCount = readCount + 1; // It's one command
    runningTransfers++;
    yieldThread(); // Until the drive is done
    runningTransfers--;
    return 0;
}

bool BootIdeSetUDMAMode(const int drive, const int mode) {
    if ((driveInfo[drive].udmaModes & (1 << mode)) == 0) {
        return false;
    }
    xbox.udmaMode = mode;
    return true;
}

// 32.7 MB/s with UDMA2, 43.6 with UDMA3, 65.5 with UDMA4 and 131 with UDMA5
static uint32_t getUDMATime(uint32_t count) {
    return count * (6 - (xbox.udmaMode ? xbox.udmaMode : 2)) / 256;
}

int BootIdeReadUDMA(const int drive, void* buffer, const uint64_t sector, const uint32_t count) {
    CHECK(sector + count <= driveInfo[drive].sectorCount);
    xbox.udmaReads++;
    countCommand();
    if (xbox.badReadMode != 0 && xbox.udmaMode >= xbox.badReadMode) {
        return 1;
    }
    fakeTime += getUDMATime(count);
    if (xbox.badUDMASector != 0 && xbox.badUDMASector >= sector && xbox.badUDMASector < sector + count) {
        return 1;
    }
    if (hostReadDisk(sector * 512, buffer, count * 512) == false) {
        return 1;
    }
    if (xbox.wrongUDMASector != 0 && xbox.wrongUDMASector >= sector && xbox.wrongUDMASector < sector + count) {
        ((uint8_t*)buffer)[(xbox.wrongUDMASector - sector) * 512 + 511] ^= 1;
    }
    return 0;
}

int BootIdeWriteUDMA(const int drive, const void* buffer, const uint64_t sector, const uint32_t count) {
    CHECK(sector >= SECTOR_CACHE3 && sector + count <= SECTOR_SYSTEM); // Only tests use it
    xbox.udmaWrites++;
    countCommand();
    if (xbox.badWriteMode != 0 && xbox.udmaMode >= xbox.badWriteMode) {
        hostWriteDisk(sector * 512, "broken", 6);
        return 1;
    }
    fakeTime += getUDMATime(count);
    if (xbox.badUDMASector != 0 && xbox.badUDMASector >= sector && xbox.badUDMASector < sector + count) {
        hostWriteDisk(sector * 512, buffer, count / 2 * 512);
        return 1;
    }
    hostWriteDisk(sector * 512, buffer, count * 512);
    if (xbox.wrongUDMASector != 0 && xbox.wrongUDMASector >= sector && xbox.wrongUDMASector < sector + count) {
        hostWriteDisk(xbox.wrongUDMASector * 512, "wrong", 5);
    }
    return 0;
}

static void addToWritesHash(const void* data, uint32_t length) {
    for (uint32_t i = 0; i < length; i++) {
        xbox.writesHash = (xbox.writesHash ^ ((const uint8_t*)data)[i]) * 16777619;
    }
}

int BootIdeWriteMultiple(const int drive, const void* buffer, const uint64_t sector, uint16_t count, uint8_t retry) {
    CHECK(sector + count <= driveInfo[drive].sectorCount);
    xbox.writeCount++;
    countCommand();
    addToWritesHash(&sector, sizeof(sector));
    addToWritesHash(buffer, count * 512);
    runningTransfers++;
    yieldThread(); // Until the drive is done
    runningTransfers--;
    fakeTime += count / 10;
    if (xbox.writesLeft == 0) {
        hostWriteDisk(sector * 512, buffer, count / 2 * 512); // It stops in the middle
        return 1;
    }
    if (xbox.writesLeft > 0) {
        xbox.writesLeft--;
    }
    return xbox.diskFails || hostWriteDisk(sector * 512, buffer, count * 512) == false;
}

int BootIdeWriteMultiplePIO(const int drive, const void* buffer, const uint64_t sector, uint16_t count, uint8_t retry) {
    return BootIdeWriteMultiple(drive, buffer, sector, count, retry);
}

int BootIdeWriteSector(const int drive, const void* buffer, const uint64_t sector, uint8_t retry) {
    return BootIdeWriteMultiple(drive, buffer, sector, 1, retry);
}

int BootIdeFlushCache(const int drive) {
    xbox.flushCount++;
    return xbox.diskFails;
}

// The rest of the hardware

uint32_t                start_mode;
bool                    isDialogRefused;
uint32_t                video_encoder = ENCODER_CONEXANT;
FlashBank               currentFlashBank;
bool                    TSOPRecoveryMode;
ModchipPins             GenPurposeIOs;
uint8_t                 A19controlModBoot;

XboxMotherboardRevision __wrap_getMotherboardRevision(void) {
    return xbox.revision;
}

bool __wrap_isTSOPSplitCapable(void) {
    return isPureXBlast() && xbox.canSplitTSOP;
}

uint8_t smcGetFanSpeed(void) {
    return xbox.fanSpeed;
}

void smcSetFanSpeed(uint8_t speed) {
    xbox.fanSpeed = speed;
}

void selectFlashBank(FlashBank bank) {
    currentFlashBank = bank;
}

// Where files end up

void __wrap_runScript(const uint8_t* file, uint32_t size, int paramCount, const int* params) {
    CHECK(size <= sizeof(lastScript));
    memcpy(lastScript, file, size);
    lastScriptSize = size;
}

void __real_FlashFileFromBuffer(const uint8_t* buffer, uint32_t size, bool askConfirm);
void __wrap_FlashFileFromBuffer(const uint8_t* buffer, uint32_t size, bool askConfirm) {
    lastFlashedSize = size;
    if (isFlashingAllowed) {
        __real_FlashFileFromBuffer(buffer, size, askConfirm);
    }
}
