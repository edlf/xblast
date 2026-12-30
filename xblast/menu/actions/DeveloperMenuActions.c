// SPDX-License-Identifier: GPL-2.0-or-later

#include "DeveloperMenuActions.h"
#include "BootVideo.h"
#include "FlashDriver.h"
#include "MenuActions.h"
#include "drivers/usb/sys/xpad.h"
#include "i2c.h"
#include "lib/cromwell/cromString.h"
#include "lib/cromwell/cromSystem.h"
#include "lpcmod_v1.h"
#include "string.h"
#include "video.h"
#include "xblast/modchip/BootLPCMod.h"
#include "xblast/modchip/XeniumBanks.h"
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
    while (cromwellLoop()) {
        if (risefall_xpad_BUTTON(TRIGGER_XPAD_KEY_A) || risefall_xpad_STATE(XPAD_STATE_START)) {
            return PageButton_Run;
        }
        if (risefall_xpad_BUTTON(TRIGGER_XPAD_PAD_RIGHT) || risefall_xpad_BUTTON(TRIGGER_XPAD_TRIGGER_RIGHT)) {
            return PageButton_Right;
        }
        if (risefall_xpad_BUTTON(TRIGGER_XPAD_PAD_LEFT) || risefall_xpad_BUTTON(TRIGGER_XPAD_TRIGGER_LEFT)) {
            return PageButton_Left;
        }
        if (risefall_xpad_BUTTON(TRIGGER_XPAD_KEY_Y)) {
            return PageButton_Y;
        }
        if (risefall_xpad_BUTTON(TRIGGER_XPAD_KEY_X)) {
            return PageButton_X;
        }
        if (risefall_xpad_BUTTON(TRIGGER_XPAD_PAD_DOWN)) {
            return PageButton_Down;
        }
        if (risefall_xpad_BUTTON(TRIGGER_XPAD_PAD_UP)) {
            return PageButton_Up;
        }
        if (risefall_xpad_BUTTON(TRIGGER_XPAD_KEY_B) || risefall_xpad_STATE(XPAD_STATE_BACK)) {
            break;
        }
    }
    return PageButton_Back;
}

static void startPage(const char* title) {
    BootVideoClearScreen(0, 0xffff);
    VIDEO_ATTR = COLOR_WHITE;
    UiHeader(title);
}

static void setLineColor(bool isSelected) {
    VIDEO_ATTR = isSelected ? COLOR_YELLOW : COLOR_WHITE;
}

typedef enum {
    LPCLine_Address,
    LPCLine_Data,
    LPCLine_Send
} LPCLine;

void LPCIOWrite(void* ignored) {
    LPCLine  line    = LPCLine_Address;
    uint16_t address = 0x00FF;
    uint8_t  data    = 0x00;

    while (true) {
        startPage("Write LPC I/O");
        setLineColor(line == LPCLine_Address);
        printk("\n\n\2Address: 0x%04X", address);
        setLineColor(line == LPCLine_Data);
        printk("\n\n\2Data: 0x%02X", data);
        setLineColor(line == LPCLine_Send);
        printk("\n\n\2Send");

        switch (waitForButton()) {
        case PageButton_Run:
            if (line == LPCLine_Address) {
                address += 0x10;
            } else if (line == LPCLine_Data) {
                data += 0x10;
            } else {
                WriteToIO(address, data);
            }
            break;
        case PageButton_Right:
            if (line == LPCLine_Address) {
                address++;
            } else {
                data++;
            }
            break;
        case PageButton_Left:
            if (line == LPCLine_Address) {
                address--;
            } else {
                data--;
            }
            break;
        case PageButton_Y:
            address += 0x1000;
            break;
        case PageButton_X:
            address -= 0x1000;
            break;
        case PageButton_Down:
            if (line < LPCLine_Send) {
                line++;
            }
            break;
        case PageButton_Up:
            if (line > LPCLine_Address) {
                line--;
            }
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
        VIDEO_ATTR = COLOR_WHITE;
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
            isSendSelected = true;
            break;
        case PageButton_Up:
            isSendSelected = false;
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
    VIDEO_ATTR = COLOR_WHITE;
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
        VIDEO_ATTR = COLOR_RED;
        printk("\n\n\n\n\n\2Data: i2c %s error!", page->error == ERR_I2C_ERROR_BUS ? "bus" : "timeout");
    }
}

static void readSMBusRegisters(SMBusPage* page) {
    page->hasResult = true;
    for (int i = 0; i < page->count; i++) {
        page->error = ReadfromSMBus(page->address, page->firstRegister + i, 1, &page->data[i]);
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
            if (page.line < SMBusLine_Count) {
                page.line++;
            }
            break;
        case PageButton_Up:
            if (page.line > SMBusLine_Address) {
                page.line--;
            }
            break;
        case PageButton_Back:
            return;
        }
    }
}

void GPIORead(void* ignored) {
    UiHeader("Read GPI/O");
    LPCMod_ReadIO(NULL);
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
    VIDEO_ATTR = COLOR_GRAY;

    for (int i = 0; i < NBTXTPARAMS; i++) {
        char line[CFG_LINE_SIZE];

        getCFGLine(&settingsPtrStruct, i, line);
        if (hasRoom && VIDEO_CURSOR_POSX < secondColumn && secondColumn + BootVideoGetStringTotalWidth(line) <= vmode.width - vmode.xmargin) {
            VIDEO_CURSOR_POSX = secondColumn;
            hasRoom           = false;
        } else {
            printk("\n");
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

void printXeniumBanks(void* ignored) {
    UiHeader("Xenium banks");
    VIDEO_ATTR = COLOR_GRAY;
#ifdef DEV_FEATURES
    XeniumBanks_print();
#endif
    UIFooter();
}
