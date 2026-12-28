#include "fakes.h"
#include "BootEEPROM.h"
#include "BootFATX.h"
#include "BootIde.h"
#include "BootVideo.h"
#include "ToolsMenuActions.h"
#include "boot.h"
#include "drivers/usb/sys/xpad.h"
#include "encoder.h"
#include "host.h"
#include "i2c.h"
#include "lpcmod_v1.h"
#include "string.h"
#include "tests.h"
#include "video.h"
#include "xblast/menu/misc/OnScreenKeyboard.h"
#include "xblast/modchip/BootLCD.h"
#include "xblast/modchip/BootLPCMod.h"
#include "xblast/settings/xblastSettings.h"
#include "xblast/settings/xblastSettingsChangeTracker.h"
#include "xblast/settings/xblastSettingsDefs.h"
#include "xblast/settings/xblastSettingsImportExport.h"

int           vsprintf(char *buf, const char *fmt, va_list args);

FakeXbox      xbox;
char          screen[16384];
char          menusShown[16384];
unsigned char lastScript[65536];
unsigned int  lastScriptSize;
unsigned int  lastFlashedSize;
const char   *typedText;
char          editedText[64];
void (*onMenu)(TEXTMENU *menu);

static char        selectPath[200];
static const char *nextSelect;
static bool        selectFailed;

void               resetXbox(unsigned short modchip, bool isXBE) {
    memset(&xbox, 0, sizeof(xbox));
    xbox.revision     = XboxMotherboardRevision_1_1;
    xbox.canSplitTSOP = true;
    xbox.fanSpeed     = 20;
    xbox.writesLeft   = -1;
    onMenu            = NULL;
    typedText         = NULL;
    lastScriptSize    = 0;
    lastFlashedSize   = 0;
    clearScreen();

    // Set again if these entries exist
    saveEEPROMPtr    = NULL;
    restoreEEPROMPtr = NULL;

    fHasHardware     = modchip;
    fSpecialEdition  = 0;
    cromwell_config  = isXBE ? XROMWELL : CROMWELL;

    memset(tsaHarddiskInfo, 0, 2 * sizeof(tsHarddiskInfo));
    tsaHarddiskInfo[0].m_fDriveExists        = 1;
    tsaHarddiskInfo[0].m_dwCountSectorsTotal = SECTOR_EXTEND;
    hostNewDisk();

    populateSettingsStructWithDefault(&LPCmodSettings);
    memcpy(&LPCmodSettings.bakeeprom, getRecoveryImage(), sizeof(EEPROMDATA));
    memset(LPCmodSettings.flashScript.scriptData, 0, sizeof(LPCmodSettings.flashScript.scriptData));
    memcpy(&LPCmodSettingsOrigFromFlash, &LPCmodSettings, sizeof(LPCmodSettings));
    setCFGFileTransferPtr(&LPCmodSettings, &settingsPtrStruct);
    settingsTrackerInit();

    memcpy(&eeprom, getRecoveryImage(), sizeof(EEPROMDATA));
    EepromCRC(eeprom.Checksum3, eeprom.TimeZoneBias, 0x5b);
    memcpy(&origEeprom, &eeprom, sizeof(EEPROMDATA));
    cleanEEPROMSettingsChangeListStruct(&eepromChangeList);
}

void formatDisk(void) {
    FATXFormatDriveC(0, false);
    FATXFormatDriveE(0, false);
}

void clearScreen(void) {
    screen[0]     = '\0';
    menusShown[0] = '\0';
}

bool contains(const char *text, const char *what) {
    return strstr(text, what) != NULL;
}

static void append(char *text, unsigned int size, const char *added) {
    const unsigned int length = strlen(text);

    if (length + strlen(added) < size) {
        strcpy(&text[length], added);
    }
}

// Menus

void startSelect(const char *path) {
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

static bool isNextSelect(const char *caption) {
    const unsigned int length = strlen(caption);

    return strncmp(nextSelect, caption, length) == 0 && (nextSelect[length] == '|' || nextSelect[length] == '\0');
}

void __wrap_TextMenu(TEXTMENU *menu, TEXTMENUITEM *selectedItem) {
    TEXTMENUITEM *found = NULL;

    append(menusShown, sizeof(menusShown), "<");
    append(menusShown, sizeof(menusShown), menu->szCaption);
    append(menusShown, sizeof(menusShown), ">");
    for (TEXTMENUITEM *item = menu->firstMenuItem; item != NULL; item = item->nextMenuItem) {
        append(menusShown, sizeof(menusShown), item->szCaption);
        append(menusShown, sizeof(menusShown), ";");
        if (nextSelect != NULL && *nextSelect != '\0' && isNextSelect(item->szCaption)) {
            found = item;
        }
    }

    if (onMenu != NULL) {
        onMenu(menu);
    } else if (nextSelect != NULL && *nextSelect != '\0') {
        if (found == NULL || found->functionPtr == NULL) {
            print("  No \"%s\" in \"%s\"\n", nextSelect, menu->szCaption);
            selectFailed = true;
            return;
        }
        nextSelect += strlen(found->szCaption);
        if (*nextSelect == '|') {
            nextSelect++;
        }
        found->functionPtr(found->functionDataPtr);
    }
}

// Screen and controller

volatile unsigned int VIDEO_ATTR;
JPEG                  jpegBackdrop;

int                   __wrap_printk(const char *format, ...) {
    char    text[1024];
    va_list args;

    va_start(args, format);
    vsprintf(text, format, args);
    va_end(args);
    append(screen, sizeof(screen), text);
    return 0;
}

bool ConfirmDialog(char *title, bool critical) {
    CHECK(strlen(title) < 300);
    append(screen, sizeof(screen), title);
    return isDialogRefused; // False is confirmed
}

bool OnScreenKeyboard(char *string, unsigned char maxLength, unsigned char line, unsigned char kbType) {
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

int              risefall_xpad_STATE(unsigned char state) {
    return 0;
}

int risefall_xpad_BUTTON(unsigned char button) {
    return 1;
}

unsigned char cromwellLoop(void) {
    return 1;
}

// Debug builds
void printTextSPI(const char *functionName, char *buffer, ...) {
}

void BootVideoClearScreen(JPEG *backdrop, int start, int end) {
}

unsigned int BootVideoGetStringTotalWidth(const char *text) {
    return strlen(text) * 8;
}

void dots(void) {
    append(screen, sizeof(screen), "... ");
}

void cromwellSuccess(void) {
    append(screen, sizeof(screen), "[ ok ]\n");
}

void cromwellWarning(void) {
    append(screen, sizeof(screen), "[ !! ]\n");
}

void cromwellError(void) {
}

void busyLED(void) {
}

void DisplayProgressBar(int current, int max, unsigned long color) {
}

void initialSetLED(unsigned char color) {
}

void assertInitLCD(void) {
}

// Drive

tsHarddiskInfo tsaHarddiskInfo[2];

int            BootIdeReadSector(const int drive, void *buffer, const uint64_t sector, int offset, int size) {
    return xbox.diskFails || hostReadDisk(sector * 512 + offset, buffer, size) == false;
}

int BootIdeWriteMultiple(const int drive, const void *buffer, const uint64_t sector, unsigned short count, unsigned char retry) {
    CHECK(sector + count <= tsaHarddiskInfo[drive].m_dwCountSectorsTotal);
    if (xbox.writesLeft == 0) {
        return 1;
    }
    if (xbox.writesLeft > 0) {
        xbox.writesLeft--;
    }
    return xbox.diskFails || hostWriteDisk(sector * 512, buffer, count * 512) == false;
}

int BootIdeWriteSector(const int drive, const void *buffer, const uint64_t sector, unsigned char retry) {
    return BootIdeWriteMultiple(drive, buffer, sector, 1, retry);
}

int BootIdeFlushCache(const int drive) {
    return xbox.diskFails;
}

// The rest of the hardware

unsigned int            cromwell_config;
bool                    isDialogRefused;
unsigned int            video_encoder = ENCODER_CONEXANT;
FlashBank               currentFlashBank;
bool                    TSOPRecoveryMode;
_GenPurposeIOs          GenPurposeIOs;
unsigned char           A19controlModBoot;

XboxMotherboardRevision __wrap_getMotherboardRevision(void) {
    return xbox.revision;
}

bool __wrap_isTSOPSplitCapable(void) {
    return isPureXBlast() && xbox.canSplitTSOP;
}

unsigned char I2CGetFanSpeed(void) {
    return xbox.fanSpeed;
}

void I2CSetFanSpeed(unsigned char speed) {
    xbox.fanSpeed = speed;
}

void selectFlashBank(FlashBank bank) {
    currentFlashBank = bank;
}

// Where files end up

void __wrap_runScript(unsigned char *file, unsigned int size, int paramCount, int *params) {
    CHECK(size <= sizeof(lastScript));
    memcpy(lastScript, file, size);
    lastScriptSize = size;
}

void __wrap_FlashFileFromBuffer(unsigned char *buffer, unsigned int size, bool askConfirm) {
    lastFlashedSize = size;
}
