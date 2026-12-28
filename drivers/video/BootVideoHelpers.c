// SPDX-License-Identifier: GPL-2.0-or-later

// 2002-09-10  agreen@warmcat.com  created

// These are helper functions for displaying bitmap video
// includes a proportional bitmap font (n x 16 pixel, 1bpp)

int sprintf(char* buf, const char* fmt, ...);

#include "BootVideo.h"
#include "defaulticons.h"
#include "fontvga.h" // brings in font struct
#include "lib/cromwell/cromString.h"
#include "lpcmod_v1.h"
#include "memory_layout.h"
#include "string.h"
#include "video.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/settings/xblastSettingsDefs.h"

#include <stdarg.h>
#include <stdlib.h>

#define WIDTH_SPACE_PIXELS 5

static uint32_t backgroundColor = COLOR_BLACK; // Until the first BootVideoUpdateBackgroundColor()

// returns number of x pixels taken up by ascii character bCharacter

static uint32_t BootVideoGetCharacterWidth(uint8_t bCharacter, bool fDouble) {
    uint32_t nWidth;
    int      nSpace = WIDTH_SPACE_PIXELS;

    if (fDouble) {
        nSpace = 8;
    }

    if (bCharacter == '\n') {
        return 0;
    }
    // we only have glyphs for 0x21 through 0x7e inclusive
    if (bCharacter < FONT_FIRST_CHAR) {
        return nSpace;
    }
    if (bCharacter > FONT_LAST_CHAR) {
        return nSpace;
    }

    nWidth = fontGlyphs[bCharacter - FONT_FIRST_CHAR].width;

    if (fDouble) {
        return nWidth << 1;
    } else {
        return nWidth;
    }
}

// returns number of x pixels taken up by string
uint32_t BootVideoGetStringTotalWidth(const char* szc) {
    uint32_t nWidth  = 0;
    bool     fDouble = false;
    while (*szc) {
        if (*szc == '\2') {
            fDouble = !fDouble;
            szc++;
        } else {
            nWidth += BootVideoGetCharacterWidth(*szc++, fDouble);
        }
    }
    return nWidth;
}

// returns width of character in pixels
// RGBA .. full-on RED is opaque --> 0xFF0000FF <-- red

static int BootVideoOverlayCharacter(
    uint32_t* pdwaTopLeftDestination,
    uint32_t  m_dwCountBytesPerLineDestination,
    RGBA      rgbaColourAndOpaqueness,
    uint8_t   bCharacter,
    bool      fDouble) {
    const FontGlyph* pGlyph;
    uint32_t         n, y, nWidth, nHeight;
    uint8_t*         pbaDestStart = (uint8_t*)pdwaTopLeftDestination;

    if (bCharacter == '\t') {
        uint32_t dw  = ((uint32_t)pdwaTopLeftDestination) % m_dwCountBytesPerLineDestination;
        uint32_t dw1 = ((dw + 1) % (32 << 2)); // distance from previous boundary
        return ((32 << 2) - dw1) >> 2;
    }

    nWidth = BootVideoGetCharacterWidth(bCharacter, fDouble);
    // we only have glyphs for 0x21 through 0x7e inclusive
    if (bCharacter < FONT_FIRST_CHAR || bCharacter > FONT_LAST_CHAR) {
        return nWidth;
    }

    pGlyph  = &fontGlyphs[bCharacter - FONT_FIRST_CHAR];
    nHeight = FONT_HEIGHT << fDouble;

    for (y = 0; y < nHeight; y++) {
        const uint8_t bRow    = pGlyph->rows[y >> fDouble];
        uint32_t*     pdwDest = (uint32_t*)pbaDestStart;

        for (n = 0; n < nWidth; n++) {
            if (bRow & (0x80 >> (n >> fDouble))) {
                pdwDest[n] = 0xff000000 | rgbaColourAndOpaqueness;
            }
        }
        pbaDestStart += m_dwCountBytesPerLineDestination;
    }

    return nWidth;
}

// returns width of string in pixels

static int BootVideoOverlayString(uint32_t* pdwaTopLeftDestination, uint32_t m_dwCountBytesPerLineDestination, RGBA rgbaOpaqueness, const char* szString) {
    uint32_t uiWidth = 0;
    bool     fDouble = 0;
    while ((*szString != 0) && (*szString != '\n')) {
        if (*szString == '\2') {
            fDouble = !fDouble;
        } else {
            uiWidth += BootVideoOverlayCharacter(
                pdwaTopLeftDestination + uiWidth, m_dwCountBytesPerLineDestination, rgbaOpaqueness, *szString, fDouble);
        }
        szString++;
    }
    return uiWidth;
}

void BootVideoUpdateBackgroundColor(void) {
    if (fSpecialEdition == MODCHIP_ID_V1_PRE_EDITION && LPCmodSettings.OSsettings.backgroundColorPreset == 1) {
        backgroundColor = COLOR_BACKGROUND_PURPLE;
    } else {
        backgroundColor = COLOR_BACKGROUND_BLUE; // Blue-ish background you've all grew so fond of!
    }
}

// NULL if it's transparent
static const IconColor* getIconColor(char symbol) {
    for (int i = 0; i < sizeof(defaultIconColors) / sizeof(defaultIconColors[0]); i++) {
        if (defaultIconColors[i].symbol == symbol) {
            return &defaultIconColors[i];
        }
    }
    return NULL;
}

static uint32_t mixColors(uint8_t front, uint8_t back, uint8_t opacity) {
    return (front * opacity + back * (255 - opacity)) >> 8;
}

void BootVideoDrawIcon(IconPicture picture, int left, int top, uint8_t opacity) {
    uint32_t* line = (uint32_t*)FB_START + vmode.width * top + left;

    for (int y = 0; y < ICON_HEIGHT; y++) {
        const char* symbols = defaultIcons[picture][y * DEFAULT_ICON_SIZE / ICON_HEIGHT];

        for (int x = 0; x < ICON_WIDTH; x++) {
            const IconColor* color = getIconColor(symbols[x * DEFAULT_ICON_SIZE / ICON_WIDTH]);

            if (color != NULL) {
                line[x] = 0xff000000 |
                          mixColors(color->red, backgroundColor >> 16, opacity) << 16 |
                          mixColors(color->green, backgroundColor >> 8, opacity) << 8 |
                          mixColors(color->blue, backgroundColor, opacity);
            }
        }
        line += vmode.width;
    }
}

void BootVideoClearScreen(int nStartLine, int nEndLine) {
    VIDEO_LEFT_MARGIN = PAGE_MARGIN;
    VIDEO_CURSOR_POSX = (vmode.xmargin + VIDEO_LEFT_MARGIN) << 2;
    VIDEO_CURSOR_POSY = vmode.ymargin;

    if (nEndLine > vmode.height) {
        nEndLine = vmode.height;
    }

    volatile uint32_t* line = (uint32_t*)FB_START + vmode.width * nStartLine;

    while (nStartLine++ < nEndLine) {
        for (int x = 0; x < vmode.width; x++) {
            line[x] = backgroundColor;
        }
        line += vmode.width;
    }
}

void BootVideoFillRectangle(uint32_t left, uint32_t top, uint32_t width, uint32_t height, uint32_t color) {
    volatile uint32_t* line = (uint32_t*)FB_START + vmode.width * top + left;

    for (uint32_t y = 0; y < height; y++) {
        for (uint32_t x = 0; x < width; x++) {
            line[x] = color;
        }
        line += vmode.width;
    }
}

void BootVideoChunkedPrint(const char* szBuffer) {
    int     n       = 0;
    int     nDone   = 0;
    uint8_t fDouble = 0;

    while (szBuffer[n] != 0) {
        if (szBuffer[n] == '\2') {
            fDouble = 1;
        }

        if (szBuffer[n] == '\n') {
            BootVideoOverlayString(
                (uint32_t*)((FB_START) + VIDEO_CURSOR_POSY * (vmode.width * 4) + VIDEO_CURSOR_POSX),
                vmode.width * 4, VIDEO_ATTR, &szBuffer[nDone]);
            nDone = n + 1;
            VIDEO_CURSOR_POSY += (16 << fDouble);
            fDouble           = 0;
            VIDEO_CURSOR_POSX = (vmode.xmargin + VIDEO_LEFT_MARGIN) << 2;
        }
        n++;
    }
    if (n != nDone) {
        VIDEO_CURSOR_POSX += BootVideoOverlayString(
                                 (uint32_t*)((FB_START) + VIDEO_CURSOR_POSY * (vmode.width * 4) + VIDEO_CURSOR_POSX),
                                 vmode.width * 4, VIDEO_ATTR, &szBuffer[nDone])
                             << 2;

        if (VIDEO_CURSOR_POSX > (vmode.width - vmode.xmargin) << 2) {
            VIDEO_CURSOR_POSY += (16 << fDouble);
            VIDEO_CURSOR_POSX = (vmode.xmargin + VIDEO_LEFT_MARGIN) << 2;
        }
    }
}

// Fix for BSD
#ifdef putchar
#undef putchar
#endif
