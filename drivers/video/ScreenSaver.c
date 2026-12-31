// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * Flies through a field of stars. They are drawn in a picture of their own, and the GPU is only told to show that one: the
 * same register that initVideo() sets. The normal picture stays as it is in the video memory, so what is drawn or saved in
 * the meantime is right.
 */

#include "ScreenSaver.h"
#include "BootVideo.h"
#include "drivers/usb/sys/xpad.h"
#include "gpu.h"
#include "lib/time/timeManagement.h"
#include "memory_layout.h"
#include "xblast/settings/xblastSettingsDefs.h"
#include <stdlib.h>

#define SCREEN_SAVER_DELAY_MS (5 * 60 * 1000)
#define BUSY_MS               1000 // Nothing that waits for input takes that long between two updates
#define FRAME_MS              20

#define COLOR_SKY  0xff000000
#define STAR_COUNT 300
#define STAR_SPEED 4 // For each frame
#define FARTHEST   1024
#define NEAREST    16

typedef struct {
    int32_t  x, y; // From the center, -FARTHEST to FARTHEST - 1. That's the whole screen when it's the farthest away.
    int32_t  distance;
    uint32_t left, top, size; // Where it is on the screen, in pixels. The size is 0 if it isn't.
} Star;

static bool     isShown;
static uint32_t idleStart;
static uint32_t lastUpdate;
static uint32_t frameTime;
static uint32_t width, height; // Of the video mode the stars are drawn for
static Star     stars[STAR_COUNT];

static void     fillSquare(uint32_t left, uint32_t top, uint32_t size, uint32_t color) {
    for (uint32_t y = top; y < top + size; y++) {
        for (uint32_t x = left; x < left + size; x++) {
            ((volatile uint32_t*)SCREEN_SAVER_START)[y * width + x] = color;
        }
    }
}

static void placeStar(Star* star, int32_t distance) {
    star->x        = rand() % (2 * FARTHEST) - FARTHEST;
    star->y        = rand() % (2 * FARTHEST) - FARTHEST;
    star->distance = distance;
    star->size     = 0;
}

static void startStars(void) {
    width  = vmode.width;
    height = vmode.height;
    for (uint32_t i = 0; i < width * height; i++) {
        ((volatile uint32_t*)SCREEN_SAVER_START)[i] = COLOR_SKY;
    }
    for (uint32_t i = 0; i < STAR_COUNT; i++) {
        placeStar(&stars[i], NEAREST + rand() % (FARTHEST - NEAREST));
    }
}

static void moveStar(Star* star) {
    const int32_t size = star->distance > FARTHEST / 2 ? 2 : 3; // Only one line would flicker on a TV
    int32_t       left, top;

    star->distance -= STAR_SPEED;
    if (star->distance >= NEAREST) {
        left = (int32_t)(width / 2) + star->x * (int32_t)(width / 2) / star->distance;
        top  = (int32_t)(height / 2) + star->y * (int32_t)(height / 2) / star->distance;
        if (left >= 0 && top >= 0 && left + size <= (int32_t)width && top + size <= (int32_t)height) {
            star->left = left;
            star->top  = top;
            star->size = size;
            return;
        }
    }
    placeStar(star, FARTHEST); // It went past
}

// The farther away, the darker
static uint32_t getStarColor(const Star* star) {
    const uint32_t level = 255 - star->distance * 224 / FARTHEST;

    return COLOR_SKY | level << 16 | level << 8 | level;
}

static void drawStars(void) {
    // Another cable can be plugged in at any time. initVideo() shows the normal picture then, maybe in another mode.
    if (width != vmode.width || height != vmode.height) {
        startStars();
    }

    for (uint32_t i = 0; i < STAR_COUNT; i++) {
        fillSquare(stars[i].left, stars[i].top, stars[i].size, COLOR_SKY);
    }
    for (uint32_t i = 0; i < STAR_COUNT; i++) {
        moveStar(&stars[i]);
        fillSquare(stars[i].left, stars[i].top, stars[i].size, getStarColor(&stars[i]));
    }
    gpuWrite(PCRTC_START, SCREEN_SAVER_START);
    frameTime = getMS();
}

bool isScreenSaverShown(void) {
    return isShown;
}

void keepScreenOn(void) {
    idleStart = getMS();
    if (isShown) {
        gpuWrite(PCRTC_START, FB_START);
        ignorePressedButtons();
        isShown = false;
    }
}

void updateScreenSaver(void) {
    const uint32_t now     = getMS();
    const bool     wasBusy = now - lastUpdate > BUSY_MS;

    lastUpdate             = now;
    if (isAnythingPressed()) {
        keepScreenOn();
    } else if (isShown) {
        if (now - frameTime >= FRAME_MS) {
            drawStars();
        }
    } else if (wasBusy || xblastSettings.OSsettings.screenSaver == 0) { // Busy: the user may be waiting for the result
        idleStart = now;
    } else if (now - idleStart >= SCREEN_SAVER_DELAY_MS) {
        startStars();
        drawStars();
        isShown = true;
    }
}
