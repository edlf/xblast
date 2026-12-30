// SPDX-License-Identifier: GPL-2.0-or-later

#include "fakes.h"
#include "string.h"
#include "tests.h"

static void     writePort(uint16_t port, uint8_t value);
static uint32_t getTime(void);
static uint32_t getElapsedTime(uint32_t start);
static void     sendAll(void);
static void     setPins(void);

// The makefile hides everything defined here from the other tests, they have an empty reloadLCDSettings()
#define WriteToIO                  writePort
#define getUS                      getTime
#define getElapseMicroSecondsSince getElapsedTime
#define wait_ms(ms)                sendAll()
#define LPCMod_WriteGenPurposeIOs  setPins
#include "xblast/menu/actions/LCDMenuActions.c"
#include "xblast/menu/textmenu/TextMenu.c"
#include "xblast/modchip/BootLCD.c"
#include "xblast/modchip/LCDRingBuffer.c"

// An HD44780, connected like on a real modchip
static struct {
    uint8_t  pins, command; // The last values of the ports
    bool     is4Bit, hasHighNibble;
    bool     isExtended; // The commands have another meaning
    uint8_t  highNibble;
    uint8_t  address;
    char     memory[128];
    uint32_t readyTime;
    uint32_t earlyCount; // What it got while it was still busy
} display;

static uint32_t now; // In us

static uint32_t getTime(void) {
    return now;
}

static uint32_t getElapsedTime(uint32_t start) {
    return now - start;
}

static void runCommand(uint8_t command) {
    display.readyTime = now + (command <= 0x03 ? 1520 : 37);
    if (command & 0x80) {
        display.address = command & 0x7F;
    } else if ((command & 0xE0) == 0x20) {
        display.isExtended = command & 0x04;
        if (command & 0x10) {
            display.readyTime = now + 100;
        }
    } else if (command == 0x01 && display.isExtended == false) {
        memset(display.memory, ' ', sizeof(display.memory));
        display.address = 0;
    }
}

static void readPins(uint8_t nibble, bool isText) {
    if (now < display.readyTime) {
        display.earlyCount++;
    }
    if (display.is4Bit == false) {
        CHECK(isText == false && (nibble == 3 || nibble == 2));
        display.is4Bit = nibble == 2;
        runCommand(nibble << 4);
    } else if (display.hasHighNibble == false) {
        display.highNibble    = nibble;
        display.hasHighNibble = true;
    } else {
        const uint8_t value   = display.highNibble << 4 | nibble;

        display.hasHighNibble = false;
        if (isText) {
            display.memory[display.address] = value;
            display.address                 = (display.address + 1) % 128;
            display.readyTime               = now + 37;
        } else {
            runCommand(value);
        }
    }
}

// The display reads its pins when E (0x04) goes back to 0
static void writePort(uint16_t port, uint8_t value) {
    if (port == LCD_DATA && isXecuter3() == false) {
        if ((display.pins & 0x04) && (value & 0x04) == 0) {
            readPins((value & 0x20) >> 2 | (value & 0x40) >> 4 | (value & 0x08) >> 2 | (value & 0x10) >> 4, value & 0x02);
        }
        display.pins = value;
    } else if (port == X3_DISP_O_DAT && isXecuter3()) {
        display.pins = value;
    } else if (port == X3_DISP_O_CMD && isXecuter3()) {
        if ((display.command & 0x04) && (value & 0x04) == 0) {
            readPins(display.pins >> 4, value & 0x01);
        }
        display.command = value;
    }
}

static void setPins(void) {
    CHECK(isPureXBlast() || GenPurposeIOs.EN_5V == 0);
}

static void sendAll(void) {
    for (int i = 0; i < 100000; i++) {
        now += 5;
        updateLCDRingBuffer();
    }
    CHECK(operationCount == 0 && step == Step_NextOperation);
}

static void startLCD(uint16_t modchip, int count, int length) {
    resetXbox(modchip, false);
    LPCmodSettings.LCDsettings.nbLines    = count;
    LPCmodSettings.LCDsettings.lineLength = length;
    LPCmodSettings.LCDsettings.enable5V   = 1;
    memset(&display, 0, sizeof(display));
    BootLCDInit();
    assertInitLCD();
    sendAll();
    CHECK(display.is4Bit && display.hasHighNibble == false && display.isExtended == false && display.earlyCount == 0);
    CHECK(strncmp(&display.memory[(length - 13 > 0) ? (length - 13) / 2 : 0], "XBlast mod V1", length < 13 ? length : 13) == 0);
    memset(display.memory, 0, sizeof(display.memory));
}

static const char* getLine(int line) {
    static char text[21];

    memcpy(text, &display.memory[xLCD.LineStart[line]], xLCD.LineSize);
    text[xLCD.LineSize] = '\0';
    return text;
}

static bool prints(bool centered, const char* text, const char* expected) {
    memset(display.memory, 0, sizeof(display.memory));
    WriteLCDLine(1, centered, text);
    sendAll();
    return strcmp(getLine(1), expected) == 0 && getLine(0)[0] == '\0' && getLine(2)[0] == '\0' && display.earlyCount == 0;
}

static void testText(void) {
    startTest("LCD: text that is centered, short or too long");
    startLCD(MODCHIP_ID_V1, 4, 16);
    CHECK(prints(JUSTIFYLEFT, "Text", "Text            "));
    CHECK(prints(CENTERSTRING, "Text", "      Text      "));
    CHECK(prints(CENTERSTRING, "Texts", "     Texts      "));
    CHECK(prints(CENTERSTRING, "\2Text", "      Text      "));
    CHECK(prints(JUSTIFYLEFT, "1234567890123456", "1234567890123456"));
    CHECK(prints(JUSTIFYLEFT, "12345678901234567890", "1234567890123456"));
    CHECK(prints(CENTERSTRING, "12345678901234567890", "1234567890123456"));
    CHECK(prints(CENTERSTRING, "", "                "));
    WriteLCDClearLine(3);
    sendAll();
    CHECK(strcmp(getLine(3), "                ") == 0);
}

static void testCustomText(void) {
    startTest("LCD: custom text");
    startLCD(MODCHIP_ID_V1, 4, 20);
    LPCmodSettings.LCDsettings.customTextBoot = 1;
    for (int i = 0; i < 4; i++) {
        sprintf(getLCDCustomString(i), "Custom %d", i);
    }
    CHECK(strcmp(LPCmodSettings.LCDsettings.customString2, "Custom 2") == 0);
    initialLCDPrint();
    sendAll();
    CHECK(strcmp(getLine(0), "Custom 0            ") == 0 && strcmp(getLine(3), "Custom 3            ") == 0);
}

static void testMenuEntry(void) {
    TEXTMENU     menu = {.szCaption = "Menu"};
    TEXTMENUITEM item = {.szCaption = "Static IP : ", .szParameter = "192.168.100.123"};

    startTest("LCD: menu entries");
    startLCD(MODCHIP_ID_V1, 4, 20);
    textMenuLCDPrint(&menu, &item);
    sendAll();
    CHECK(strcmp(getLine(2), "Static IP :         ") == 0 && strcmp(getLine(3), "     192.168.100.123") == 0);

    // Doesn't fit
    startLCD(MODCHIP_ID_V1, 4, 8);
    textMenuLCDPrint(&menu, &item);
    sendAll();
    CHECK(strcmp(getLine(2), "Static I") == 0 && strcmp(getLine(3), "192.168.") == 0);
}

static void testModchips(void) {
    static const uint16_t modchips[] = {MODCHIP_ID_V1, MODCHIP_ID_XX1, MODCHIP_ID_XXOPX, MODCHIP_ID_X3};

    startTest("LCD: every modchip");
    for (int i = 0; i < sizeof(modchips) / sizeof(modchips[0]); i++) {
        startLCD(modchips[i], 4, 20);
        CHECK(prints(JUSTIFYLEFT, "0123456789 abcXYZ~", "0123456789 abcXYZ~  "));
    }
}

static void testFullQueue(void) {
    startTest("LCD: more text than what can wait");
    startLCD(MODCHIP_ID_V1, 4, 20);
    for (int i = 0; i < 100; i++) {
        WriteLCDLine(i % 4, JUSTIFYLEFT, "First");
    }
    sendAll();
    CHECK(strncmp(getLine(0), "First ", 6) == 0 && display.hasHighNibble == false && display.earlyCount == 0);
    CHECK(prints(JUSTIFYLEFT, "Next", "Next                "));

    // Off
    LPCmodSettings.LCDsettings.enable5V = 0;
    assertInitLCD();
    WriteLCDLine(0, JUSTIFYLEFT, "Text");
    WriteLCDCommand(DISP_CLEAR);
    CHECK(operationCount == 0 && xLCD.enable == 0);
}

static void testNewSettings(void) {
    char value[20];

    startTest("LCD: changing the type in the menu");
    startLCD(MODCHIP_ID_V1, 4, 20);
    LCDChangeLCDType(value);
    sendAll();
    CHECK(strcmp(value, "KS0073") == 0 && xLCD.LineStart[1] == 0x20 && xLCD.LineStart[3] == 0x60);
    CHECK(prints(JUSTIFYLEFT, "Text", "Text                "));
    LCDChangeLCDType(value);
    CHECK(strcmp(value, "HD44780") == 0 && xLCD.LineStart[1] == 0x40 && xLCD.LineStart[3] == 0x54);

    startTest("LCD: loading other settings");
    for (int wasOn = 0; wasOn < 2; wasOn++) {
        startLCD(MODCHIP_ID_V1, 4, 20);
        if (wasOn == 0) {
            LPCmodSettings.LCDsettings.enable5V = 0;
            reloadLCDSettings();
            CHECK(xLCD.enable == 0);

            LPCmodSettings.LCDsettings.lineLength = 255;
            reloadLCDSettings();
            CHECK(LPCmodSettings.LCDsettings.lineLength == HDD4780_DEFAULT_LINELGTH);
        }
        memset(&display, 0, sizeof(display));
        display.is4Bit                            = wasOn;
        LPCmodSettings.LCDsettings.enable5V       = 1;
        LPCmodSettings.LCDsettings.nbLines        = 2;
        LPCmodSettings.LCDsettings.lineLength     = 16;
        LPCmodSettings.LCDsettings.lcdType        = LCDTYPE_KS0073;
        LPCmodSettings.LCDsettings.customTextBoot = 1;
        strcpy(getLCDCustomString(1), "Custom");
        reloadLCDSettings();
        sendAll();
        CHECK(xLCD.enable && xLCD.nbLines == 2 && xLCD.LineSize == 16 && xLCD.LineStart[1] == 0x20);
        CHECK(strcmp(getLine(1), "Custom          ") == 0 && display.earlyCount == 0);
    }
}

// Scripts can do it. What's still waiting has to arrive.
static void testTurnedOnAgain(void) {
    startTest("LCD: turned on again while it gets text");
    for (int steps = 0; steps < 200; steps++) {
        startLCD(MODCHIP_ID_V1, 4, 20);
        WriteLCDLine(1, JUSTIFYLEFT, "Text");
        for (int i = 0; i < steps; i++) {
            now += 20;
            updateLCDRingBuffer();
        }
        assertInitLCD();
        sendAll();
        CHECK(strcmp(getLine(1), "Text                ") == 0 && display.earlyCount == 0);
    }
}

void testLcd(void) {
    static char* const texts[4] = {"First", "Second", "Third", "Fourth"};

    startTest("LCD: number of lines");
    for (int count = 1; count <= 4; count++) {
        startLCD(MODCHIP_ID_V1, count, 20);
        for (int i = 0; i < 4; i++) {
            WriteLCDLine(i, JUSTIFYLEFT, texts[i]);
        }
        sendAll();
        for (int i = 0; i < 4; i++) {
            CHECK(strncmp(getLine(i), (i < count) ? texts[i] : "", (i < count) ? strlen(texts[i]) : 1) == 0);
        }
    }

    testText();
    testCustomText();
    testMenuEntry();
    testModchips();
    testFullQueue();
    testNewSettings();
    testTurnedOnAgain();
}
