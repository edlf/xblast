// SPDX-License-Identifier: GPL-2.0-or-later

// Tests all of the RAM, including where XBlast OS was running. By the time this runs there is no OS left:
// no interrupts, no heap, no controllers. Everything it needs is in one RAMTEST_BLOCK_SIZE block, which moves to
// another place to test the RAM it was using. All of the state must therefore stay free of pointers.

#include "ramtestStandalone.h"
#include "fontvga.h"
#include "i2cRegisters.h"
#include "ramtestEngine.h"

#define HOLD_MS 2000 // Way past the 64ms in which RAM has to be refreshed

#define SMBUS_TIMEOUT      100000
#define SMC_ADDRESS        0x10
#define SMC_RESET          0x02
#define SMC_LED_MODE       0x07
#define SMC_LED_STATES     0x08
#define SMC_INTERRUPT      0x11
#define SMC_RESET_REBOOT   0x01
#define SMC_RESET_POWEROFF 0x80
#define SMC_INT_POWER      0x01
#define SMC_INT_EJECT      0x20
#define ACPI_TIMER_IO      0x8008
#define ACPI_TICKS_PER_MS  3375
#define TSC_TICKS_PER_MS   2000000                             // Faster than any CPU found in an Xbox, only a fallback for the timer above
#define NV_PCRTC_START     (*(volatile uint32_t*)(0xFD600800)) // RAM address of the picture
#define SCREEN_MOVE_MS     100                                 // The video chip can show the old picture until the next frame

#define LED_TESTING 0xAA // Blinking orange
#define LED_GOOD    0x0F // Green
#define LED_BAD     0xF0 // Red

#define COLOR_BACKGROUND 0xFF012F53
#define COLOR_TITLE      0xFFFFEF37
#define COLOR_TEXT       0xFFC8C8C8
#define COLOR_GOOD       0xFF40FF40
#define COLOR_BAD        0xFFFF4040
#define COLOR_BAR        0xFFFF00FF

#define SPACE_WIDTH 5
#define BAR_HEIGHT  14

enum {
    ROW_TITLE   = 0,
    ROW_STATUS  = 2,
    ROW_STEP    = 3,
    ROW_BAR     = 4,
    ROW_ERRORS  = 6,
    ROW_TABLE   = 8,
    ROW_FAULTS  = 14,
    ROW_BUTTONS = 24
};

typedef enum {
    Area_Main,
    Area_Block,
    Area_Framebuffer
} TestArea;

static struct {
    RamTestParams params;
    RamTestResult result;
    uint32_t      block;         // Where we are running
    uint32_t      otherBlock;    // Where we were running, or can move to
    uint32_t      untestedBlock; // Set if there was no way to get out of a block to test it
    uint32_t      pass;
    TestArea      area;
    uint32_t      shownErrors;
    uint32_t      shownStep;
    uint32_t      shownBar;
    uint32_t      led;
    uint32_t      pollCount;
} state;

// GCC can call these on its own
void* memset(void* dest, int value, uint32_t size) {
    uint8_t* d = dest;
    while (size--) {
        *d++ = value;
        asm volatile("" : : : "memory"); // Or GCC turns this loop into a call to memset
    }
    return dest;
}

void* memcpy(void* dest, const void* src, uint32_t size) {
    uint8_t*       d = dest;
    const uint8_t* s = src;
    while (size--) {
        *d++ = *s++;
        asm volatile("" : : : "memory");
    }
    return dest;
}

/* ---------------------------------------- Hardware ---------------------------------------- */

static inline void outByte(uint16_t port, uint8_t value) {
    asm volatile("outb %0, %1" : : "a"(value), "Nd"(port));
}

static inline uint8_t inByte(uint16_t port) {
    uint8_t value;
    asm volatile("inb %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static inline void outWord(uint16_t port, uint16_t value) {
    asm volatile("outw %0, %1" : : "a"(value), "Nd"(port));
}

static inline uint16_t inWord(uint16_t port) {
    uint16_t value;
    asm volatile("inw %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static inline uint32_t inDword(uint16_t port) {
    uint32_t value;
    asm volatile("inl %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static inline uint64_t readTsc(void) {
    uint64_t value;
    asm volatile("rdtsc" : "=A"(value));
    return value;
}

// Every wait has a limit, a problem on the bus should not stop the RAM test
static bool smcTransfer(uint8_t command, bool isRead, uint8_t* value) {
    for (uint32_t retry = 0; retry < 5; retry++) {
        uint32_t timeout = SMBUS_TIMEOUT;
        uint8_t  status;

        while ((inWord(I2C_STATUS) & I2C_STATUS_BUS_BUSY) && --timeout)
            ; // Busy with another master

        outByte(I2C_ADDRESS, (SMC_ADDRESS << 1) | (isRead ? I2C_ADDRESS_READ : 0));
        outByte(I2C_REGISTER, command);
        if (isRead == false) {
            outWord(I2C_DATA, *value);
        }
        outWord(I2C_STATUS, inWord(I2C_STATUS)); // Clear old errors
        outByte(I2C_CONTROL, I2C_CONTROL_START | I2C_CONTROL_BYTE);

        do {
            status = inByte(I2C_STATUS);
        } while ((status & I2C_STATUS_ENDED) == 0 && timeout && --timeout);

        if (timeout && (status & I2C_STATUS_ENDED) == I2C_STATUS_DONE) {
            if (isRead) {
                *value = inByte(I2C_DATA);
            }
            return true;
        }
    }
    return false;
}

static bool smcRead(uint8_t command, uint8_t* value) {
    return smcTransfer(command, true, value);
}

static void smcWrite(uint8_t command, uint8_t value) {
    smcTransfer(command, false, &value);
}

static void setLed(uint8_t states) {
    if (state.led != states) {
        state.led = states;
        smcWrite(SMC_LED_STATES, states);
        smcWrite(SMC_LED_MODE, 1);
    }
}

// With interrupts off nobody else answers the SMC, so the buttons on the console only work because of this
static void pollButtons(void) {
    uint8_t reason;

    if (smcRead(SMC_INTERRUPT, &reason)) {
        if (reason & (SMC_INT_POWER | SMC_INT_EJECT)) {
            smcWrite(SMC_RESET, (reason & SMC_INT_POWER) ? SMC_RESET_POWEROFF : SMC_RESET_REBOOT);
            while (1)
                ;
        }
    }
}

/* ---------------------------------------- Screen ---------------------------------------- */

static uint32_t rowY(uint32_t row) {
    return state.params.fbMarginY + 24 + row * FONT_HEIGHT;
}

static uint32_t leftX(void) {
    return state.params.fbMarginX + 40;
}

static uint32_t rightX(void) {
    return state.params.fbWidth - leftX();
}

static void fillRect(uint32_t x, uint32_t y, uint32_t endX, uint32_t endY, uint32_t color) {
    for (; y < endY && y < state.params.fbHeight; y++) {
        volatile uint32_t* line = (volatile uint32_t*)(state.params.fbPixels + y * state.params.fbStride);
        for (uint32_t i = x; i < endX && i < state.params.fbWidth; i++) {
            line[i] = color;
        }
    }
}

static void clearRow(uint32_t row) {
    fillRect(leftX(), rowY(row), rightX(), rowY(row + 1), COLOR_BACKGROUND);
}

static bool isInFont(char character) {
    return character >= FONT_FIRST_CHAR && character <= FONT_LAST_CHAR;
}

static uint32_t getCharWidth(char character) {
    return isInFont(character) ? fontGlyphs[character - FONT_FIRST_CHAR].width : SPACE_WIDTH;
}

static uint32_t getTextWidth(const char* text) {
    uint32_t width = 0;

    for (; *text; text++) {
        width += getCharWidth(*text);
    }
    return width;
}

static void drawGlyph(uint32_t x, uint32_t top, uint32_t color, const FontGlyph* glyph) {
    for (uint32_t y = 0; y < FONT_HEIGHT && top + y < state.params.fbHeight; y++) {
        volatile uint32_t* line = (volatile uint32_t*)(state.params.fbPixels + (top + y) * state.params.fbStride);
        for (uint32_t i = 0; i < glyph->width && x + i < state.params.fbWidth; i++) {
            if (glyph->rows[y] & (0x80 >> i)) {
                line[x + i] = color;
            }
        }
    }
}

// Returns where the next character goes
static uint32_t drawText(uint32_t x, uint32_t row, uint32_t color, const char* text) {
    for (; *text; text++) {
        if (isInFont(*text)) {
            drawGlyph(x, rowY(row), color, &fontGlyphs[*text - FONT_FIRST_CHAR]);
        }
        x += getCharWidth(*text);
    }
    return x;
}

static void drawCentered(uint32_t row, uint32_t color, const char* text) {
    drawText((state.params.fbWidth - getTextWidth(text)) / 2, row, color, text);
}

static uint32_t drawNumber(uint32_t x, uint32_t row, uint32_t color, uint32_t value) {
    char     text[11];
    uint32_t i = sizeof(text) - 1;

    text[i]    = '\0';
    do {
        text[--i] = '0' + value % 10;
        value /= 10;
    } while (value);
    return drawText(x, row, color, &text[i]);
}

static uint32_t drawHex(uint32_t x, uint32_t row, uint32_t color, uint32_t value) {
    char text[11];

    text[0] = '0';
    text[1] = 'x';
    for (uint32_t i = 0; i < 8; i++) {
        uint32_t digit = (value >> (28 - i * 4)) & 0xF;
        text[2 + i]    = digit < 10 ? '0' + digit : 'A' + digit - 10;
    }
    text[10] = '\0';
    return drawText(x, row, color, text);
}

static void drawStatus(void) {
    uint32_t x = leftX();

    clearRow(ROW_STATUS);
    x = drawText(x, ROW_STATUS, COLOR_TEXT, "Pass ");
    x = drawNumber(x, ROW_STATUS, COLOR_TEXT, state.pass);
    x = drawText(x, ROW_STATUS, COLOR_TEXT, "     Testing ");
    if (state.area == Area_Block) {
        drawText(x, ROW_STATUS, COLOR_TEXT, "where this test was running");
    } else if (state.area == Area_Framebuffer) {
        drawText(x, ROW_STATUS, COLOR_TEXT, "video memory");
    } else {
        x = drawNumber(x, ROW_STATUS, COLOR_TEXT, state.params.ramSize / (1024 * 1024));
        drawText(x, ROW_STATUS, COLOR_TEXT, "MB");
    }
}

static void drawStep(uint32_t step) {
    uint32_t x = leftX();

    clearRow(ROW_STEP);
    x = drawText(x, ROW_STEP, COLOR_TEXT, "Step ");
    x = drawNumber(x, ROW_STEP, COLOR_TEXT, step + 1);
    x = drawText(x, ROW_STEP, COLOR_TEXT, " of ");
    x = drawNumber(x, ROW_STEP, COLOR_TEXT, RAMTEST_STEPS);
    drawText(x, ROW_STEP, COLOR_TEXT, step < RAMTEST_STEPS - 4 ? ": March C-" : ": random data");
}

static void drawResults(void) {
    const RamTestResult* result = &state.result;
    uint32_t             x      = leftX();
    uint32_t             column = (rightX() - leftX()) / (RAMTEST_CHIPS + 1);

    for (uint32_t row = ROW_ERRORS; row < ROW_BUTTONS; row++) {
        clearRow(row);
    }

    x = drawText(x, ROW_ERRORS, COLOR_TEXT, "Errors: ");
    x = drawNumber(x, ROW_ERRORS, result->errors ? COLOR_BAD : COLOR_GOOD, result->errors);
    if (state.untestedBlock) {
        x = drawText(x, ROW_ERRORS, COLOR_BAD, "     Could not test 64KB at ");
        drawHex(x, ROW_ERRORS, COLOR_BAD, state.untestedBlock);
    }

    for (uint32_t chip = 0; chip < RAMTEST_CHIPS; chip++) {
        x = drawText(leftX() + column * (chip + 1), ROW_TABLE, COLOR_TEXT, "Chip ");
        drawNumber(x, ROW_TABLE, COLOR_TEXT, chip + 1);
    }
    for (uint32_t segment = 0; segment < state.params.ramSize / RAMTEST_SEGMENT_SIZE && segment < RAMTEST_SEGMENTS; segment++) {
        uint32_t row = ROW_TABLE + 1 + segment;
        x            = drawNumber(leftX(), row, COLOR_TEXT, segment * 64);
        x            = drawText(x, row, COLOR_TEXT, "-");
        x            = drawNumber(x, row, COLOR_TEXT, (segment + 1) * 64);
        drawText(x, row, COLOR_TEXT, "MB");
        for (uint32_t chip = 0; chip < RAMTEST_CHIPS; chip++) {
            uint32_t errors = result->chipErrors[segment][chip];
            drawNumber(leftX() + column * (chip + 1), row, errors ? COLOR_BAD : COLOR_GOOD, errors);
        }
    }

    if (result->faultCount) {
        drawText(leftX(), ROW_FAULTS, COLOR_TEXT, "First bad addresses:");
    }
    for (uint32_t i = 0; i < result->faultCount; i++) {
        uint32_t row = ROW_FAULTS + 1 + i;
        x            = drawHex(leftX(), row, COLOR_BAD, result->faults[i].address);
        x            = drawText(x, row, COLOR_TEXT, "   Expected ");
        x            = drawHex(x, row, COLOR_TEXT, result->faults[i].expected);
        x            = drawText(x, row, COLOR_TEXT, "   Read ");
        drawHex(x, row, COLOR_TEXT, result->faults[i].actual);
    }

    state.shownErrors = result->errors;
}

static void drawBar(uint32_t done, uint32_t total) {
    uint32_t left  = leftX();
    uint32_t width = (rightX() - left) * done / total;
    uint32_t top   = rowY(ROW_BAR) + 1;

    if (width != state.shownBar) {
        if (width < state.shownBar) {
            fillRect(left, top, rightX(), top + BAR_HEIGHT, COLOR_BACKGROUND);
            state.shownBar = 0;
        }
        fillRect(left + state.shownBar, top, left + width, top + BAR_HEIGHT, COLOR_BAR);
        state.shownBar = width;
    }
}

static void drawScreen(void) {
    fillRect(0, 0, state.params.fbWidth, state.params.fbHeight, COLOR_BACKGROUND);
    drawCentered(ROW_TITLE, COLOR_TITLE, "XBlast OS full RAM test");
    drawCentered(ROW_BUTTONS, COLOR_TEXT, "Runs until stopped. Eject: reboot     Power: turn off");
    state.shownStep = UINT32_MAX;
    state.shownBar  = 0;
    drawStatus();
    drawResults();
}

/* ---------------------------------------- Test ---------------------------------------- */

bool ramtestProgress(uint32_t step, uint32_t done, uint32_t total, const RamTestResult* result) {
    if (result->errors) {
        setLed(LED_BAD);
    }

    if (step != state.shownStep) {
        state.shownStep = step;
        drawStep(step);
    }
    if (result->errors != state.shownErrors) {
        drawResults();
    }
    drawBar(done, total);

    if (++state.pollCount % 32 == 0) {
        pollButtons();
    }
    return false;
}

bool ramtestHold(uint32_t ms) {
    for (; ms >= 100; ms -= 100) {
        uint32_t timerStart = inDword(ACPI_TIMER_IO);
        uint64_t tscStart   = readTsc();
        while (inDword(ACPI_TIMER_IO) - timerStart < 100 * ACPI_TICKS_PER_MS && readTsc() - tscStart < 100 * TSC_TICKS_PER_MS)
            ;
        pollButtons();
    }
    return false;
}

static void testRange(TestArea area, uint32_t start, uint32_t end, uint32_t holdMs) {
    RamRange range;
    range.start = start;
    range.end   = end;
    state.area  = area;
    drawStatus();
    ramtestRun(&range, 1, RAMTEST_ALL_CHIPS, holdMs, &state.result);
}

// Everything but the framebuffer and the block we are running from
static void testMain(void) {
    RamRange ranges[3];
    uint32_t count = 0;
    uint32_t start = 0;

    while (start < state.params.ramSize) {
        uint32_t holeStart = state.params.ramSize;
        uint32_t holeEnd   = state.params.ramSize;

        // Next hole from here
        if (state.block >= start && state.block < holeStart) {
            holeStart = state.block;
            holeEnd   = state.block + RAMTEST_BLOCK_SIZE;
        }
        if (state.params.fbStart >= start && state.params.fbStart < holeStart) {
            holeStart = state.params.fbStart;
            holeEnd   = state.params.fbEnd;
        }
        if (holeStart > start) {
            ranges[count].start = start;
            ranges[count].end   = holeStart;
            count++;
        }
        start = holeEnd;
    }

    state.area = Area_Main;
    drawStatus();
    ramtestRun(ranges, count, RAMTEST_ALL_CHIPS, HOLD_MS, &state.result);
}

// Shows the screen from the other place, which testMain already tested. Testing RAM that is on screen makes it flicker.
static void moveScreen(void) {
    uint32_t from             = state.params.fbStart;
    uint32_t to               = state.params.otherFbStart;

    state.params.fbPixels     = state.params.fbPixels - from + to;
    state.params.fbEnd        = state.params.fbEnd - from + to;
    state.params.fbStart      = to;
    state.params.otherFbStart = from;

    // The screen is drawn through another address than the one being tested, neither can stay in the cache
    asm volatile("wbinvd" : : : "memory");
    drawScreen();
    NV_PCRTC_START = to;
    ramtestHold(SCREEN_MOVE_MS);
}

static void testFramebuffer(void) {
    uint32_t start = state.params.fbStart;
    uint32_t end   = state.params.fbEnd;

    state.area     = Area_Framebuffer;
    moveScreen();
    testRange(Area_Framebuffer, start, end, HOLD_MS);
}

// Continues in ramtestMain, running from the other block
static void moveToOtherBlock(void) {
    uint32_t  from   = state.block;
    uint32_t  to     = state.otherBlock;
    uint32_t* src    = (uint32_t*)from;
    uint32_t* dest   = (uint32_t*)to;

    state.block      = to;
    state.otherBlock = from;
    asm volatile("" : : : "memory"); // state has to be up to date before it is copied
    for (uint32_t i = 0; i < RAMTEST_BLOCK_SIZE / 4; i++) {
        dest[i] = src[i];
    }
    asm volatile("wbinvd\n\t"
                 "xor %%eax, %%eax\n\t"
                 "jmp *%0" : : "d"(to) : "eax", "memory");
    __builtin_unreachable();
}

static void finishPass(void) {
    testFramebuffer();
    state.pass++;
    setLed(state.result.errors ? LED_BAD : LED_GOOD);
}

__attribute__((noreturn, used)) void ramtestMain(const RamTestParams* params, uint32_t block) {
    if (params) {
        state.params     = *params;
        state.block      = block;
        state.otherBlock = params->otherBlock;
        state.pass       = 1;
        setLed(LED_TESTING);
        drawScreen();
    } else {
        // Just moved, test where we were running
        testRange(Area_Block, state.otherBlock, state.otherBlock + RAMTEST_BLOCK_SIZE, HOLD_MS);
        finishPass();
    }

    while (1) {
        uint32_t errors;

        testMain();

        // Do not move into bad RAM
        errors = state.result.errors;
        testRange(Area_Block, state.otherBlock, state.otherBlock + RAMTEST_BLOCK_SIZE, 0);
        if (state.result.errors == errors) {
            state.untestedBlock = 0;
            moveToOtherBlock();
        }

        state.untestedBlock = state.block;
        finishPass();
    }
}
