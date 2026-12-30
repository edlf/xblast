// SPDX-License-Identifier: GPL-2.0-or-later

#include "fakes.h"
#include "memory_layout.h"
#include "tests.h"

// The makefile hides everything defined here from the other tests
static uint8_t framebuffer[FB_SIZE];

#undef FB_START
#define FB_START framebuffer
#include "drivers/video/BootVideoHelpers.c"

static uint32_t shown[FB_SIZE / sizeof(uint32_t)]; // When it was saved

static void     setColor(uint8_t preset) {
    LPCmodSettings.OSsettings.backgroundColorPreset = preset;
    BootVideoUpdateBackgroundColor();
}

// What's shown again, after a menu
static bool isRestored(uint32_t background) {
    const uint32_t* pixels = (const uint32_t*)framebuffer;

    BootVideoClearScreen(0, 0xffff);
    restoreScreen();
    for (int i = 0; i < FB_SIZE / sizeof(uint32_t); i++) {
        if (pixels[i] != (shown[i] == COLOR_BACKGROUND_BLUE ? background : shown[i])) {
            return false;
        }
    }
    return true;
}

static void testSavedScreen(void) {
    startTest("Video: the saved copy gets the new background color");
    resetXbox(MODCHIP_ID_V1, false);
    setModchip(MODCHIP_ID_V1, true); // Only the Pre-Edition has another color
    initSavedScreen();
    setColor(0);
    BootVideoClearScreen(0, 0xffff);
    VIDEO_ATTR = COLOR_WHITE;
    BootVideoChunkedPrint("\2XBlast OS\2\nModchip");
    BootVideoDrawIcon(ICON_MENU, 100, 100, 0xff);
    memcpy(shown, framebuffer, FB_SIZE);
    saveScreen();
    CHECK(isRestored(COLOR_BACKGROUND_BLUE));

    setColor(1);
    CHECK(isRestored(COLOR_BACKGROUND_PURPLE));
    CHECK(isRestored(COLOR_BACKGROUND_PURPLE));
    setColor(0);
    CHECK(isRestored(COLOR_BACKGROUND_BLUE));

    // Changed before it's saved
    setColor(1);
    BootVideoClearScreen(0, 0xffff);
    memcpy(shown, framebuffer, FB_SIZE);
    saveScreen();
    CHECK(isRestored(COLOR_BACKGROUND_PURPLE));
    setModchip(MODCHIP_ID_V1, false);
    setColor(1);
    CHECK(backgroundColor == COLOR_BACKGROUND_BLUE);
    free(savedScreen);
}

static void testNoMemory(void) {
    bool isClear = true;

    startTest("Video: not enough memory for the saved copy");
    resetXbox(MODCHIP_ID_V1, false);
    failingAllocation = 1;
    initSavedScreen();
    CHECK(savedScreen == NULL);
    setColor(0);
    memset(framebuffer, 0x55, FB_SIZE);
    saveScreen();
    restoreScreen();
    for (uint32_t i = 0; i < vmode.width * vmode.height; i++) {
        isClear = isClear && ((const uint32_t*)framebuffer)[i] == COLOR_BACKGROUND_BLUE;
    }
    CHECK(isClear);
}

void testVideo(void) {
    testSavedScreen();
    testNoMemory();
}
