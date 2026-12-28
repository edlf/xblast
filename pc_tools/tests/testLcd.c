// SPDX-License-Identifier: GPL-2.0-or-later

#include "fakes.h"
#include "string.h"
#include "tests.h"

// The makefile hides everything defined here from the other tests, they have an empty assertInitLCD()
#include "xblast/menu/textmenu/TextMenu.c"
#include "xblast/modchip/BootLCD.c"

static char     lines[4][21];
static int      line, column;
static uint32_t lostCount; // Characters outside of the display

void            putInLCDRingBuffer(uint8_t data, uint8_t RS, uint16_t delay) {
    if (RS != 0) {
        if (line >= 0 && line < xLCD.nbLines && column < xLCD.LineSize) {
            lines[line][column++] = data;
        } else {
            lostCount++;
        }
    } else if (data & DISP_DDRAM_SET) {
        line   = -1;
        column = 0;
        for (int i = 0; i < 4; i++) {
            if ((data & 0x7F) == xLCD.LineStart[i]) {
                line = i;
            }
        }
    }
}

static void startLCD(int count, int length) {
    resetXbox(NO_MODCHIP, false);
    LPCmodSettings.LCDsettings.nbLines    = count;
    LPCmodSettings.LCDsettings.lineLength = length;
    BootLCDInit();
    xLCD.enable = 1;
    memset(lines, 0, sizeof(lines));
    lostCount = 0;
}

static bool prints(bool centered, const char* text, const char* expected) {
    memset(lines, 0, sizeof(lines));
    xLCD.PrintLine(1, centered, text);
    return strcmp(lines[1], expected) == 0 && lines[0][0] == '\0' && lines[2][0] == '\0' && lostCount == 0;
}

static void testText(void) {
    startTest("LCD: text that is centered, short or too long");
    startLCD(4, 16);
    CHECK(prints(JUSTIFYLEFT, "Text", "Text            "));
    CHECK(prints(CENTERSTRING, "Text", "      Text      "));
    CHECK(prints(CENTERSTRING, "Texts", "     Texts      "));
    CHECK(prints(CENTERSTRING, "\2Text", "      Text      "));
    CHECK(prints(JUSTIFYLEFT, "1234567890123456", "1234567890123456"));
    CHECK(prints(JUSTIFYLEFT, "12345678901234567890", "1234567890123456"));
    CHECK(prints(CENTERSTRING, "12345678901234567890", "1234567890123456"));
    CHECK(prints(CENTERSTRING, "", "                "));
    xLCD.ClearLine(3);
    CHECK(strcmp(lines[3], "                ") == 0);
}

static void testCustomText(void) {
    startTest("LCD: custom text");
    startLCD(4, 20);
    LPCmodSettings.LCDsettings.customTextBoot = 1;
    for (int i = 0; i < 4; i++) {
        sprintf(getLCDCustomString(i), "Custom %d", i);
    }
    CHECK(strcmp(LPCmodSettings.LCDsettings.customString2, "Custom 2") == 0);
    initialLCDPrint();
    CHECK(strcmp(lines[0], "Custom 0            ") == 0 && strcmp(lines[3], "Custom 3            ") == 0);
}

static void testMenuEntry(void) {
    TEXTMENU     menu = {.szCaption = "Menu"};
    TEXTMENUITEM item = {.szCaption = "Static IP : ", .szParameter = "192.168.100.123"};

    startTest("LCD: menu entries");
    startLCD(4, 20);
    textMenuLCDPrint(&menu, &item);
    CHECK(strcmp(lines[2], "Static IP :         ") == 0 && strcmp(lines[3], "     192.168.100.123") == 0);

    // Doesn't fit
    startLCD(4, 8);
    textMenuLCDPrint(&menu, &item);
    CHECK(strcmp(lines[2], "Static I") == 0 && strcmp(lines[3], "192.168.") == 0);
}

void testLcd(void) {
    static char* const texts[4] = {"First", "Second", "Third", "Fourth"};

    startTest("LCD: number of lines");
    for (int count = 1; count <= 4; count++) {
        startLCD(count, 20);
        for (int i = 0; i < 4; i++) {
            xLCD.PrintLine(i, JUSTIFYLEFT, texts[i]);
        }
        CHECK(lostCount == 0);
        for (int i = 0; i < 4; i++) {
            CHECK(strncmp(lines[i], (i < count) ? texts[i] : "", (i < count) ? strlen(texts[i]) : 1) == 0);
        }
    }

    testText();
    testCustomText();
    testMenuEntry();
}
