// SPDX-License-Identifier: GPL-2.0-or-later

#include "fakes.h"
#include "memory_layout.h"
#include "tests.h"
#include "xblast/settings/xblastSettings.h"

// The makefile hides everything defined here from the other tests
static uint8_t framebuffer[FB_SIZE];

#undef FB_START
#define FB_START framebuffer
#include "drivers/video/BootVideoHelpers.c"
#include "xblast/menu/iconmenu/Icons.c"

static uint32_t getShownPixel(uint32_t x, uint32_t y) {
    return ((const uint32_t*)framebuffer)[y * vmode.width + x];
}

static bool isShown(uint32_t color) {
    for (uint32_t i = 0; i < vmode.width * vmode.height; i++) {
        if (((const uint32_t*)framebuffer)[i] == color) {
            return true;
        }
    }
    return false;
}

static void testThemes(void) {
    startTest("Video: themes");
    resetXbox(MODCHIP_ID_V1, false);
    for (int i = 0; i < THEME_COUNT; i++) {
        xblastSettings.OSsettings.theme = i;
        const Theme* theme              = getTheme();

        CHECK(strcmp(theme->name, getThemeName(i)) == 0);
        CHECK(theme->title != theme->selected && theme->text != theme->selected && theme->text != theme->title);
        BootVideoClearScreen(0, 0xffff);
        CHECK(getShownPixel(0, 0) == theme->background && isShown(theme->selected) == false);
        drawIcon(ICON_MENU, 100, 100, 0xff);
        CHECK(getShownPixel(100, 100) == theme->background); // Transparent
        // The highlighted row, mixing the colors makes them a bit darker
        CHECK(getShownPixel(100 + 32, 100 + 20) == 0xff000000 + (mixColors(theme->selected >> 16, 0, 0xff) << 16) +
                                                       (mixColors(theme->selected >> 8, 0, 0xff) << 8) + mixColors(theme->selected, 0, 0xff));
    }
    xblastSettings.OSsettings.theme = THEME_COUNT;
    CHECK(getThemeName(THEME_COUNT) == NULL && strcmp(getTheme()->name, "Graphite") == 0);
}

static void testSavedScreen(void) {
    static uint32_t shown[FB_SIZE / sizeof(uint32_t)]; // When it was saved

    startTest("Video: the saved copy of the screen");
    resetXbox(MODCHIP_ID_V1, false);
    initSavedScreen();
    BootVideoClearScreen(0, 0xffff);
    textColor = getTheme()->text;
    BootVideoChunkedPrint("\2XBlast OS\2\nModchip");
    drawIcon(ICON_MENU, 100, 100, 0xff);
    memcpy(shown, framebuffer, FB_SIZE);
    saveScreen();
    BootVideoClearScreen(0, 0xffff);
    CHECK(memcmp(shown, framebuffer, FB_SIZE) != 0);
    restoreScreen();
    CHECK(memcmp(shown, framebuffer, FB_SIZE) == 0);
    free(savedScreen);
}

static void testNoMemory(void) {
    bool isClear = true;

    startTest("Video: not enough memory for the saved copy");
    resetXbox(MODCHIP_ID_V1, false);
    failingAllocation = 1;
    initSavedScreen();
    CHECK(savedScreen == NULL);
    memset(framebuffer, 0x55, FB_SIZE);
    saveScreen();
    restoreScreen();
    for (uint32_t i = 0; i < vmode.width * vmode.height; i++) {
        isClear = isClear && ((const uint32_t*)framebuffer)[i] == getTheme()->background;
    }
    CHECK(isClear);
}

void testVideo(void) {
    testThemes();
    testSavedScreen();
    testNoMemory();
}
