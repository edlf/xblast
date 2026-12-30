// SPDX-License-Identifier: GPL-2.0-or-later

// 2002-09-10  agreen@warmcat.com  created

// These are helper functions for displaying bitmap video
// includes a proportional bitmap font (n x 16 pixel, 1bpp)

#include "BootVideo.h"
#include "ModchipRegisters.h"
#include "defaulticons.h"
#include "fontvga.h"
#include "memory_layout.h"
#include "string.h"
#include "video.h"
#include <stddef.h>
#include <stdlib.h>

#define TOGGLE_BIG_LETTERS '\2' // In a text. Big letters are twice the size, until the next one or the end of the line.
#define TAB_WIDTH          32

static uint32_t* getPixel(uint32_t x, uint32_t y) {
    return (uint32_t*)FB_START + vmode.width * y + x;
}

// ----------------------------------------------------------------------------
// Text

// NULL if the font doesn't have it, that's drawn as a space
static const FontGlyph* getGlyph(uint8_t character) {
    if (character < FONT_FIRST_CHAR || character > FONT_LAST_CHAR) {
        return NULL;
    }
    return &fontGlyphs[character - FONT_FIRST_CHAR];
}

static uint32_t getCharacterWidth(char character, bool isBig) {
    const FontGlyph* glyph = getGlyph(character);

    if (character == '\n') {
        return 0;
    }
    if (glyph == NULL) {
        return isBig ? 8 : 5;
    }
    return isBig ? glyph->width * 2 : glyph->width;
}

uint32_t BootVideoGetStringTotalWidth(const char* text) {
    uint32_t width = 0;
    bool     isBig = false;

    for (; *text != '\0'; text++) {
        if (*text == TOGGLE_BIG_LETTERS) {
            isBig = !isBig;
        } else {
            width += getCharacterWidth(*text, isBig);
        }
    }
    return width;
}

static void drawGlyph(const FontGlyph* glyph, bool isBig) {
    const uint32_t scale = isBig ? 2 : 1;
    uint32_t*      line  = getPixel(textX, textY);

    for (uint32_t y = 0; y < FONT_HEIGHT * scale; y++) {
        for (uint32_t x = 0; x < glyph->width * scale; x++) {
            if (glyph->rows[y / scale] & (0x80 >> (x / scale))) {
                line[x] = textColor;
            }
        }
        line += vmode.width;
    }
}

static uint32_t getLineStart(void) {
    return vmode.xmargin + textLeftMargin;
}

static void printCharacter(char character, bool isBig) {
    const FontGlyph* glyph = getGlyph(character);

    if (character == '\t') {
        // From where lines start. That's a tab stop too, so a status that has its own line starts there.
        textX += -(textX - getLineStart()) % TAB_WIDTH;
        return;
    }
    if (glyph != NULL) {
        drawGlyph(glyph, isBig);
    }
    textX += getCharacterWidth(character, isBig);
}

static void startNewLine(bool hadBigLetters) {
    textX = getLineStart();
    textY += hadBigLetters ? FONT_HEIGHT * 2 : FONT_HEIGHT;
}

void BootVideoChunkedPrint(const char* text) {
    bool isBig         = false;
    bool hasBigLetters = false; // Anywhere in this line

    for (; *text != '\0'; text++) {
        if (*text == '\n') {
            startNewLine(hasBigLetters);
            isBig         = false;
            hasBigLetters = false;
        } else if (*text == TOGGLE_BIG_LETTERS) {
            isBig         = !isBig;
            hasBigLetters = true;
        } else {
            printCharacter(*text, isBig);
        }
    }
    if (textX > vmode.width - vmode.xmargin) {
        startNewLine(hasBigLetters);
    }
}

// ----------------------------------------------------------------------------
// The background and icons

// 0 if it's transparent
static uint32_t getIconColor(char symbol) {
    if (symbol == ICON_SELECTED_SYMBOL) {
        return getTheme()->selected;
    }
    for (int i = 0; i < sizeof(defaultIconColors) / sizeof(defaultIconColors[0]); i++) {
        if (defaultIconColors[i].symbol == symbol) {
            return defaultIconColors[i].color;
        }
    }
    return 0;
}

static uint32_t mixColors(uint8_t front, uint8_t back, uint8_t opacity) {
    return (front * opacity + back * (255 - opacity)) >> 8;
}

void BootVideoDrawIcon(IconPicture picture, int left, int top, uint8_t opacity) {
    const uint32_t background = getTheme()->background;
    uint32_t*      line       = getPixel(left, top);

    for (int y = 0; y < ICON_HEIGHT; y++) {
        const char* symbols = defaultIcons[picture][y * DEFAULT_ICON_SIZE / ICON_HEIGHT];

        for (int x = 0; x < ICON_WIDTH; x++) {
            const uint32_t color = getIconColor(symbols[x * DEFAULT_ICON_SIZE / ICON_WIDTH]);

            if (color != 0) {
                line[x] = 0xff000000 |
                          mixColors(color >> 16, background >> 16, opacity) << 16 |
                          mixColors(color >> 8, background >> 8, opacity) << 8 |
                          mixColors(color, background, opacity);
            }
        }
        line += vmode.width;
    }
}

void BootVideoClearScreen(int startLine, int endLine) {
    textLeftMargin = PAGE_MARGIN;
    textX          = getLineStart();
    textY          = vmode.ymargin;

    if (endLine > vmode.height) {
        endLine = vmode.height;
    }
    if (startLine < endLine) {
        BootVideoFillRectangle(0, startLine, vmode.width, endLine - startLine, getTheme()->background);
    }
}

void BootVideoFillRectangle(uint32_t left, uint32_t top, uint32_t width, uint32_t height, uint32_t color) {
    uint32_t* line = getPixel(left, top);

    for (uint32_t y = 0; y < height; y++) {
        for (uint32_t x = 0; x < width; x++) {
            line[x] = color;
        }
        line += vmode.width;
    }
}

// ----------------------------------------------------------------------------
// Copy of the screen

static uint32_t* savedScreen; // NULL if there wasn't enough memory

void             initSavedScreen(void) {
    savedScreen = malloc(FB_SIZE);
}

void saveScreen(void) {
    if (savedScreen == NULL) {
        return;
    }
    memcpy(savedScreen, (void*)FB_START, FB_SIZE);
}

void restoreScreen(void) {
    if (savedScreen == NULL) {
        BootVideoClearScreen(0, 0xffff);
        return;
    }
    memcpy((void*)FB_START, savedScreen, FB_SIZE);
}
