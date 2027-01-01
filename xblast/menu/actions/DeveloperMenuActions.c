// SPDX-License-Identifier: GPL-2.0-or-later

#include "DeveloperMenuActions.h"
#include "BootVideo.h"
#include "FlashDriver.h"
#include "MenuActions.h"
#include "drivers/usb/sys/xpad.h"
#include "i2c.h"
#include "lib/misc/backgroundTasks.h"
#include "lib/misc/print.h"
#include "lib/misc/threads.h"
#include "string.h"
#include "video.h"
#include "xblast/modchip/ModchipControl.h"
#include "xblast/modchip/UserBanks.h"
#include "xblast/settings/xblastSettingsImportExport.h"

// What can be pressed on the pages where a value is chosen
typedef enum {
    PageButton_Run, // A or Start
    PageButton_Right,
    PageButton_Left,
    PageButton_Y,
    PageButton_X,
    PageButton_Down,
    PageButton_Up,
    PageButton_Back
} PageButton;

static PageButton waitForButton(void) {
    while (true) {
        runBackgroundTasks();
        if (isAcceptPressed()) {
            return PageButton_Run;
        }
        if (isRightPressed() || isRightTriggerHeld()) {
            return PageButton_Right;
        }
        if (isLeftPressed() || isLeftTriggerHeld()) {
            return PageButton_Left;
        }
        if (isYPressed()) {
            return PageButton_Y;
        }
        if (isXPressed()) {
            return PageButton_X;
        }
        if (isDownPressed()) {
            return PageButton_Down;
        }
        if (isUpPressed()) {
            return PageButton_Up;
        }
        if (isCancelPressed()) {
            break;
        }
    }
    return PageButton_Back;
}

static void startPage(const char* title) {
    BootVideoClearScreen(0, 0xffff);
    textColor = getTheme()->text;
    UiHeader(title);
}

static void setLineColor(bool isSelected) {
    textColor = isSelected ? getTheme()->selected : getTheme()->text;
}

typedef enum {
    LPCLine_Address,
    LPCLine_Data,
    LPCLine_Send
} LPCLine;

typedef struct {
    LPCLine  line; // The selected one
    uint16_t address;
    uint8_t  data;
} LPCPage;

static void drawLPCWritePage(const LPCPage* page) {
    startPage("Write LPC I/O");
    setLineColor(page->line == LPCLine_Address);
    printk("\n\n\2Address: 0x%04X", page->address);
    setLineColor(page->line == LPCLine_Data);
    printk("\n\n\2Data: 0x%02X", page->data);
    setLineColor(page->line == LPCLine_Send);
    printk("\n\n\2Send");
}

// The data can also be changed while "Send" is selected
static void changeLPCValue(LPCPage* page, int change) {
    if (page->line == LPCLine_Address) {
        page->address += change;
    } else {
        page->data += change;
    }
}

void LPCIOWrite(void* ignored) {
    LPCPage page = {.line = LPCLine_Address, .address = 0x00FF, .data = 0x00};

    while (true) {
        drawLPCWritePage(&page);
        switch (waitForButton()) {
        case PageButton_Run:
            if (page.line == LPCLine_Send) {
                WriteToIO(page.address, page.data);
            } else {
                changeLPCValue(&page, 0x10);
            }
            break;
        case PageButton_Right:
            changeLPCValue(&page, 1);
            break;
        case PageButton_Left:
            changeLPCValue(&page, -1);
            break;
        case PageButton_Y:
            page.address += 0x1000;
            break;
        case PageButton_X:
            page.address -= 0x1000;
            break;
        case PageButton_Down:
            page.line = page.line == LPCLine_Send ? LPCLine_Address : page.line + 1;
            break;
        case PageButton_Up:
            page.line = page.line == LPCLine_Address ? LPCLine_Send : page.line - 1;
            break;
        case PageButton_Back:
            return;
        }
    }
}

void LPCIORead(void* ignored) {
    bool     isSendSelected = false; // Or the address
    uint16_t address        = 0x00FF;
    uint8_t  data           = 0x00;

    while (true) {
        startPage("Read LPC I/O");
        setLineColor(isSendSelected == false);
        printk("\n\n\2Address: 0x%04X", address);
        setLineColor(isSendSelected);
        printk("\n\n\2Send");
        textColor = getTheme()->text;
        printk("\n\n\n\n\n\2Data: 0x%02X", data);

        switch (waitForButton()) {
        case PageButton_Run:
            if (isSendSelected) {
                data = ReadFromIO(address);
            } else {
                address += 0x10;
            }
            break;
        case PageButton_Right:
            address++;
            break;
        case PageButton_Left:
            address--;
            break;
        case PageButton_Y:
            address += 0x1000;
            break;
        case PageButton_X:
            address -= 0x1000;
            break;
        case PageButton_Down:
        case PageButton_Up:
            isSendSelected = isSendSelected == false;
            break;
        case PageButton_Back:
            return;
        }
    }
}

#define SMBUS_MAX_COUNT 16 // Registers that fit on the page

typedef enum {
    SMBusLine_Address,
    SMBusLine_Register,
    SMBusLine_Count
} SMBusLine;

typedef struct {
    SMBusLine line; // The selected one
    uint8_t   address;
    uint8_t   firstRegister;
    int       count;
    uint32_t  data[SMBUS_MAX_COUNT];
    uint32_t  error;
    bool      hasResult; // The data or the error is of what's selected now
} SMBusPage;

static void drawSMBusPage(const SMBusPage* page) {
    startPage("Read SMBus");
    setLineColor(page->line == SMBusLine_Address);
    printk("\n\n\2Address: 0x%02X", page->address);
    setLineColor(page->line == SMBusLine_Register);
    printk("\n\n\2Register: 0x%02X", page->firstRegister);
    setLineColor(page->line == SMBusLine_Count);
    printk("\n\n\2Count: 0x%02X", page->count);
    textColor = getTheme()->text;
    printk("\n\n\2Press A or Enter to execute.");

    if (page->hasResult == false) {
        return;
    }
    if (page->error == ERR_SUCCESS) {
        char text[SMBUS_MAX_COUNT * 3 + 1], *end = text;

        for (int i = 0; i < page->count; i++) {
            end += sprintf(end, "%02X ", page->data[i]);
        }
        printk("\n\n\n\n\n\2Data: \2%s", text);
    } else {
        textColor = getTheme()->bad;
        printk("\n\n\n\n\n\2Data: i2c %s error!", page->error == ERR_I2C_ERROR_BUS ? "bus" : "timeout");
    }
}

static void readSMBusRegisters(SMBusPage* page) {
    page->hasResult = true;
    for (int i = 0; i < page->count; i++) {
        page->error = i2cRead(page->address, page->firstRegister + i, 1, &page->data[i]);
        if (page->error != ERR_SUCCESS) {
            break;
        }
    }
}

static void changeSMBusLine(SMBusPage* page, int amount) {
    page->hasResult = false;
    switch (page->line) {
    case SMBusLine_Address:
        page->address = (page->address + amount) & 0x7F; // It has 7 bits
        break;
    case SMBusLine_Register:
        page->firstRegister += amount;
        break;
    case SMBusLine_Count:
        page->count += amount;
        if (page->count < 1) {
            page->count = 1;
        } else if (page->count > SMBUS_MAX_COUNT) {
            page->count = SMBUS_MAX_COUNT;
        }
        break;
    }
}

void SMBusRead(void* ignored) {
    SMBusPage page = {.count = 1};

    while (true) {
        const int bigStep = page.line == SMBusLine_Count ? 4 : 0x10;

        drawSMBusPage(&page);

        switch (waitForButton()) {
        case PageButton_Run:
            readSMBusRegisters(&page);
            break;
        case PageButton_Right:
            changeSMBusLine(&page, 1);
            break;
        case PageButton_Left:
            changeSMBusLine(&page, -1);
            break;
        case PageButton_Y:
            changeSMBusLine(&page, bigStep);
            break;
        case PageButton_X:
            changeSMBusLine(&page, -bigStep);
            break;
        case PageButton_Down:
            page.line = page.line == SMBusLine_Count ? SMBusLine_Address : page.line + 1;
            break;
        case PageButton_Up:
            page.line = page.line == SMBusLine_Address ? SMBusLine_Count : page.line - 1;
            break;
        case PageButton_Back:
            return;
        }
    }
}

void GPIORead(void* ignored) {
    UiHeader("Read GPI/O");
    readModchipPins();
    printk("\n\n\2GPO : 0b%u%u%u%u", GenPurposeIOs.GPO3, GenPurposeIOs.GPO2, GenPurposeIOs.GPO1, GenPurposeIOs.GPO0);
    printk("\n\n\2GPI : 0b%u%u", GenPurposeIOs.GPI1, GenPurposeIOs.GPI0);
    printk("\n\n\2A19Ctrl : 0b%u", GenPurposeIOs.A19BufEn);
    printk("\n\n\2EN_5V : 0b%u", GenPurposeIOs.EN_5V);
    UIFooter();
}

#define SETTINGS_COLUMN_WIDTH 240 // In pixels

// As in xblast.cfg. In two columns where they fit, or the page is too long for 480 lines.
void settingsPrintData(void* ignored) {
    const uint32_t secondColumn = vmode.xmargin + PAGE_MARGIN + SETTINGS_COLUMN_WIDTH;
    bool           hasRoom      = false; // Next to the last one

    UiHeader("Persistent settings");
    textColor = getTheme()->dimText;

    for (int i = 0; i < SETTING_COUNT; i++) {
        char line[CFG_LINE_SIZE];

        getCFGLine(&xblastSettings, i, line);
        if (hasRoom && textX < secondColumn && secondColumn + BootVideoGetStringTotalWidth(line) <= vmode.width - vmode.xmargin) {
            textX   = secondColumn;
            hasRoom = false;
        } else {
            if (i != 0) { // No empty line above, all of them only just fit
                printk("\n");
            }
            hasRoom = true;
        }
        printk("%s", line);
    }
    UIFooter();
}

void printBiosIdentifier(void* ignored) {
    const struct BiosIdentifier biosID = getBiosIdentifierFromFlash();

    UiHeader("Print BIOS Identifier");

    printk("\n\nMagic : %.4s", biosID.Magic);
    printk("\nHeader Version : %u", biosID.HeaderVersion);
    printk("\nXbox Version : %02X", biosID.XboxVersion);
    printk("\nVideo Encoder : %02X", biosID.VideoEncoder);
    printk("\nHeader Patch : %02X", biosID.HeaderPatch);
    printk("\nOption1 : %02X", biosID.Option1);
    printk("\nOption2 : %02X", biosID.Option2);
    printk("\nOption3 : %02X", biosID.Option3);
    printk("\nBios Size : %u", biosID.BiosSize);
    printk("\nName : %.32s", biosID.Name);
    printk("\nMD5 :");
    for (int i = 0; i < sizeof(biosID.MD5Hash); i++) {
        printk(" %02X", biosID.MD5Hash[i]);
    }

    UIFooter();
}

void printUserBanks(void* ignored) {
    UiHeader("User banks");
    textColor = getTheme()->dimText;
#ifdef DEV_FEATURES
    UserBanks_print();
#endif
    UIFooter();
}

void printFreeStacks(void* ignored) {
    UiHeader("Free thread space");
    textColor = getTheme()->text;
    printk("\n\nThe least each stack ever had, in bytes.\nOnly the threads that were used since XBlast OS started.\n");
    for (const Thread* thread = getFirstThread(); thread != NULL; thread = thread->next) {
        printk("\n%s: %u of %u free", thread->name, getFreeStack(thread), thread->stackSize);
    }
    UIFooter();
}
