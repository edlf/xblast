#include "fakes.h"
#include "string.h"
#include "tests.h"

// The makefile hides everything defined here from the other tests, they have an empty assertInitLCD()
#include "lib/LPCMod/BootLCD.c"

static char         lines[4][21];
static int          line, column;
static unsigned int lostCount; // Characters outside of the display

void                putInLCDRingBuffer(unsigned char data, unsigned char RS, unsigned short delay) {
    if (RS != 0) {
        if (line >= 0 && line < xLCD.nbLines && column < xLCD.LineSize) {
            lines[line][column++] = data;
        } else {
            lostCount++;
        }
    } else if (data & DISP_DDRAM_SET) {
        const unsigned char starts[4] = {xLCD.Line1Start, xLCD.Line2Start, xLCD.Line3Start, xLCD.Line4Start};

        line                          = -1;
        column                        = 0;
        for (int i = 0; i < 4; i++) {
            if ((data & 0x7F) == starts[i]) {
                line = i;
            }
        }
    }
}

void testLcd(void) {
    static char *const texts[4] = {"First", "Second", "Third", "Fourth"};

    startTest("LCD: number of lines");
    for (int count = 1; count <= 4; count++) {
        resetXbox(NO_MODCHIP, false);
        LPCmodSettings.LCDsettings.nbLines    = count;
        LPCmodSettings.LCDsettings.lineLength = 20;
        BootLCDInit();
        xLCD.enable = 1;
        memset(lines, 0, sizeof(lines));
        lostCount = 0;
        for (int i = 0; i < 4; i++) {
            xLCD.PrintLine[i](JUSTIFYLEFT, texts[i]);
        }
        CHECK(lostCount == 0);
        for (int i = 0; i < 4; i++) {
            CHECK(strncmp(lines[i], (i < count) ? texts[i] : "", (i < count) ? strlen(texts[i]) : 1) == 0);
        }
    }
}
