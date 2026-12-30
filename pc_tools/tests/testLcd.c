// SPDX-License-Identifier: GPL-2.0-or-later

#include "fakeLcd.h"
#include "fakes.h"
#include "string.h"
#include "tests.h"

static uint32_t getTime(void);
static uint32_t getSameTime(uint32_t us);
static void     sendAll(void);
static void     setPins(void);
static void     passTime(void);

// The makefile hides everything defined here from the other tests, they have an empty reloadLCDSettings()
#define WriteToIO                 fakeLcdWrite
#define getTimerTicks             getTime
#define getTicksForUS             getSameTime
#define wait_ms(ms)               sendAll()
#define LPCMod_WriteGenPurposeIOs setPins
#define runBackgroundTasks        passTime
#include "xblast/menu/actions/LCDMenuActions.c"
#include "xblast/menu/textmenu/TextMenu.c"
#include "xblast/modchip/BootLCD.c"
#include "xblast/modchip/LCDRingBuffer.c"
#include "xblast/modchip/ModxoLCD.c"

static uint32_t getTime(void) {
    return fakeLcdTime;
}

// It has 1 tick per us
static uint32_t getSameTime(uint32_t us) {
    return us;
}

static void setPins(void) {
    CHECK(isPureXBlast() || GenPurposeIOs.EN_5V == 0);
}

static void passTime(void) {
    fakeLcdTime += 5;
    updateLCDRingBuffer();
}

static void sendAll(void) {
    for (int i = 0; i < 1000000 && isLCDRingBufferBusy(); i++) {
        passTime();
    }
    CHECK(isLCDRingBufferBusy() == false);
    fakeLcdTime += 10000;
}

static void startLCDType(uint16_t modchip, int count, int length, uint8_t type, uint8_t address) {
    resetXbox(modchip, false);
    LPCmodSettings.LCDsettings.lcdType    = type;
    LPCmodSettings.LCDsettings.i2cAddress = address;
    LPCmodSettings.LCDsettings.nbLines    = count;
    LPCmodSettings.LCDsettings.lineLength = length;
    LPCmodSettings.LCDsettings.enable5V   = 1;
    resetFakeLcd();
    BootLCDInit();
    assertInitLCD();
    sendAll();
    CHECK((fakeLcd.is4Bit || type == LCDTYPE_US2066) && fakeLcd.isOff == false && fakeLcd.hasHighNibble == false && fakeLcd.isExtended == false && fakeLcd.earlyCount == 0);
    CHECK(strncmp(&fakeLcd.memory[(length - 13 > 0) ? (length - 13) / 2 : 0], "XBlast mod V1", length < 13 ? length : 13) == 0);
    memset(fakeLcd.memory, 0, sizeof(fakeLcd.memory));
}

static void startLCD(uint16_t modchip, int count, int length) {
    startLCDType(modchip, count, length, LCDTYPE_HD44780, FAKE_ADAPTER_ADDRESS);
}

static const char* getLine(int line) {
    static char text[21];

    memcpy(text, &fakeLcd.memory[xLCD.LineStart[line]], xLCD.LineSize);
    text[xLCD.LineSize] = '\0';
    return text;
}

static bool prints(bool centered, const char* text, const char* expected) {
    memset(fakeLcd.memory, 0, sizeof(fakeLcd.memory));
    WriteLCDLine(1, centered, text);
    sendAll();
    return strcmp(getLine(1), expected) == 0 && getLine(0)[0] == '\0' && getLine(2)[0] == '\0' && fakeLcd.earlyCount == 0;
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
    TEXTMENU     menu = {.caption = "Menu"};
    TEXTMENUITEM item = {.caption = "Static IP : ", .value = "192.168.100.123"};

    startTest("LCD: menu entries");
    startLCD(MODCHIP_ID_V1, 4, 20);
    textMenuLCDPrint(&menu, &item);
    sendAll();
    CHECK(strcmp(getLine(2), "Static IP :         ") == 0 && strcmp(getLine(3), "     192.168.100.123") == 0);

    // In a menu with a column of values
    strcpy(item.caption, "LCD type ");
    strcpy(item.value, "US2066");
    textMenuLCDPrint(&menu, &item);
    sendAll();
    CHECK(strcmp(getLine(2), "LCD type            ") == 0 && strcmp(getLine(3), "              US2066") == 0);
    item.value[0] = '\0';
    textMenuLCDPrint(&menu, &item);
    sendAll();
    CHECK(strcmp(getLine(3), "                    ") == 0);
    strcpy(item.caption, "Static IP : ");
    strcpy(item.value, "192.168.100.123");

    // Doesn't fit
    startLCD(MODCHIP_ID_V1, 4, 8);
    textMenuLCDPrint(&menu, &item);
    sendAll();
    CHECK(strcmp(getLine(2), "Static I") == 0 && strcmp(getLine(3), "192.168.") == 0);
}

static void testModchips(void) {
    static const uint16_t modchips[] = {MODCHIP_ID_V1, MODCHIP_ID_XX1, MODCHIP_ID_XXOPX, MODCHIP_ID_X3, MODCHIP_ID_MODXO};

    startTest("LCD: every modchip");
    for (int i = 0; i < sizeof(modchips) / sizeof(modchips[0]); i++) {
        startLCD(modchips[i], 4, 20);
        CHECK(prints(JUSTIFYLEFT, "0123456789 abcXYZ~", "0123456789 abcXYZ~  "));
    }
}

static void testModxoDisplays(void) {
    static const struct {
        uint8_t type, address;
    } displays[] = {
        {LCDTYPE_HD44780, FAKE_ADAPTER_ADDRESS},
        { LCDTYPE_KS0073, FAKE_ADAPTER_ADDRESS},
        { LCDTYPE_US2066,  FAKE_US2066_ADDRESS},
    };

    startTest("LCD: displays of a Modxo");
    for (int i = 0; i < sizeof(displays) / sizeof(displays[0]); i++) {
        const bool isOled = displays[i].type == LCDTYPE_US2066;

        startLCDType(MODCHIP_ID_MODXO, 4, 20, displays[i].type, displays[i].address);
        CHECK(fakeLcd.isBacklightOn == (isOled == false) && fakeLcd.contrast == (isOled ? 20 * 255 / 100 : 0));
        CHECK(xLCD.LineStart[1] == (displays[i].type == LCDTYPE_HD44780 ? 0x40 : 0x20));
        for (int line = 0; line < 4; line++) {
            WriteLCDLine(line, CENTERSTRING, "0123 abcXYZ~");
        }
        setLCDContrast(80);
        WriteLCDLine(1, JUSTIFYLEFT, "Next");
        finishLCDText();
        CHECK(strcmp(getLine(0), "    0123 abcXYZ~    ") == 0 && strcmp(getLine(3), getLine(0)) == 0);
        CHECK(strcmp(getLine(1), "Next                ") == 0 && fakeLcd.earlyCount == 0);
        CHECK(fakeLcd.contrast == (isOled ? 204 : 0));

        setLCDBacklight(0);
        sendAll();
        CHECK(fakeLcd.isBacklightOn == false);
        setLCDBacklight(1);
        sendAll();
        CHECK(fakeLcd.isBacklightOn == (isOled == false) && fakeLcd.earlyCount == 0);

        // Whatever is still waiting, or only half sent
        for (int steps = 0; steps < 200; steps += 3) {
            WriteLCDLine(1, JUSTIFYLEFT, "Text");
            for (int j = 0; j < steps; j++) {
                fakeLcdTime += 100;
                updateLCDRingBuffer();
            }
            reloadLCDSettings();
            sendAll();
            CHECK(prints(JUSTIFYLEFT, "Again", "Again               "));

            WriteLCDLine(1, JUSTIFYLEFT, "Text");
            for (int j = 0; j < steps; j++) {
                fakeLcdTime += 100;
                updateLCDRingBuffer();
            }
            LPCmodSettings.LCDsettings.enable5V = 0;
            assertInitLCD();
            sendAll();
            CHECK(fakeLcd.isOff && fakeLcd.isBacklightOn == false && xLCD.enable == 0);
            LPCmodSettings.LCDsettings.enable5V = 1;
            assertInitLCD();
            sendAll();
            CHECK(prints(JUSTIFYLEFT, "On", "On                  ") && fakeLcd.isOff == false);
        }
    }

    // Nobody answers
    startLCD(MODCHIP_ID_MODXO, 4, 20);
    LPCmodSettings.LCDsettings.i2cAddress = 0x20;
    reloadLCDSettings();
    memset(fakeLcd.memory, 0, sizeof(fakeLcd.memory));
    CHECK(prints(JUSTIFYLEFT, "Text", ""));
}

static void testModxoMenu(void) {
    char value[20];

    startTest("LCD: type and address in the menu, with a Modxo");
    startLCD(MODCHIP_ID_MODXO, 4, 20);
    for (int address = 0x28 + 0x10; address <= 0x3F; address++) {
        LCDIncreaseAddress(value);
        CHECK(strtol(value, NULL, 0) == address && LPCmodSettings.LCDsettings.i2cAddress == address);
    }
    LCDIncreaseAddress(value);
    CHECK(strcmp(value, "0x3F") == 0);
    for (int i = 0; i < 20; i++) {
        LCDDecreaseAddress(value);
        CHECK(isLCDAddress(LPCmodSettings.LCDsettings.i2cAddress));
    }
    CHECK(strcmp(value, "0x20") == 0);

    LCDChangeLCDType(value);
    CHECK(strcmp(value, "KS0073") == 0);
    LCDChangeLCDType(value);
    CHECK(strcmp(value, "US2066") == 0);
    LPCmodSettings.LCDsettings.i2cAddress = FAKE_US2066_ADDRESS - 1;
    resetFakeLcd();
    LCDIncreaseAddress(value);
    sendAll();
    CHECK(strcmp(value, "0x3C") == 0 && strcmp(getLine(0), "   XBlast mod V1    ") == 0 && fakeLcd.earlyCount == 0);
    LCDChangeLCDType(value);
    CHECK(strcmp(value, "HD44780") == 0);

    // Off: it only changes the settings
    startLCD(MODCHIP_ID_MODXO, 4, 20);
    LPCmodSettings.LCDsettings.enable5V = 0;
    assertInitLCD();
    sendAll();
    LCDChangeLCDType(value);
    LCDIncreaseAddress(value);
    CHECK(isLCDRingBufferBusy() == false && xLCD.enable == 0 && LPCmodSettings.LCDsettings.lcdType == LCDTYPE_KS0073);
}

static void testFullQueue(void) {
    startTest("LCD: more text than what can wait");
    startLCD(MODCHIP_ID_V1, 4, 20);
    for (int i = 0; i < 100; i++) {
        WriteLCDLine(i % 4, JUSTIFYLEFT, "First");
    }
    sendAll();
    CHECK(strncmp(getLine(0), "First ", 6) == 0 && fakeLcd.hasHighNibble == false && fakeLcd.earlyCount == 0);
    CHECK(prints(JUSTIFYLEFT, "Next", "Next                "));

    // Off
    LPCmodSettings.LCDsettings.enable5V = 0;
    assertInitLCD();
    WriteLCDLine(0, JUSTIFYLEFT, "Text");
    WriteLCDCommand(DISP_CLEAR);
    CHECK(isLCDRingBufferBusy() == false && xLCD.enable == 0);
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
        resetFakeLcd();
        LPCmodSettings.LCDsettings.enable5V       = 1;
        LPCmodSettings.LCDsettings.nbLines        = 2;
        LPCmodSettings.LCDsettings.lineLength     = 16;
        LPCmodSettings.LCDsettings.lcdType        = LCDTYPE_KS0073;
        LPCmodSettings.LCDsettings.customTextBoot = 1;
        strcpy(getLCDCustomString(1), "Custom");
        reloadLCDSettings();
        sendAll();
        CHECK(xLCD.enable && xLCD.nbLines == 2 && xLCD.LineSize == 16 && xLCD.LineStart[1] == 0x20);
        CHECK(strcmp(getLine(1), "Custom          ") == 0 && fakeLcd.earlyCount == 0);
    }
}

// Scripts can do it. What's still waiting has to arrive.
static void testTurnedOnAgain(void) {
    startTest("LCD: turned on again while it gets text");
    for (int steps = 0; steps < 200; steps++) {
        startLCD(MODCHIP_ID_V1, 4, 20);
        WriteLCDLine(1, JUSTIFYLEFT, "Text");
        for (int i = 0; i < steps; i++) {
            fakeLcdTime += 20;
            updateLCDRingBuffer();
        }
        assertInitLCD();
        sendAll();
        CHECK(strcmp(getLine(1), "Text                ") == 0 && fakeLcd.earlyCount == 0);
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
    testModxoDisplays();
    testModxoMenu();
    testFullQueue();
    testNewSettings();
    testTurnedOnAgain();
}
