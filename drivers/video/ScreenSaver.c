// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * The GPU can replace each level of red, green and blue by another one while it sends the picture to the encoder. Games
 * use that for their gamma ramp. It works the same with every encoder and cable, and the video memory doesn't change: what
 * is drawn or saved while the screen is dimmed stays right.
 *
 * initVideo() doesn't touch these registers, so the screen stays dimmed when another cable is plugged in.
 */

#include "ScreenSaver.h"
#include "drivers/usb/sys/xpad.h"
#include "gpu.h"
#include "lib/time/timeManagement.h"
#include "xblast/settings/xblastSettingsDefs.h"

#define SCREEN_SAVER_DELAY_MS (5 * 60 * 1000)
#define BUSY_MS               1000 // Nothing that waits for input takes that long between two updates
#define DIM_DIVISOR           3    // Of the brightness
#define LEVEL_COUNT           256

static bool     isDimmed;
static uint32_t oldControl; // PRAMDAC_GENERAL_CONTROL of the normal picture
static uint32_t idleStart;
static uint32_t lastUpdate;

// Always all of it: according to nxdk, starting anywhere else can damage the other levels
static void     loadPalette(uint32_t divisor) {
    gpuWrite8(VGA_PALETTE_MASK, 0xff);
    gpuWrite8(VGA_PALETTE_INDEX, 0);
    for (uint32_t level = 0; level < LEVEL_COUNT; level++) {
        for (int color = 0; color < 3; color++) {
            gpuWrite8(VGA_PALETTE_VALUE, level / divisor);
        }
    }
}

static void dimScreen(void) {
    oldControl = gpuRead(PRAMDAC_GENERAL_CONTROL);
    loadPalette(DIM_DIVISOR);
    gpuWrite(PRAMDAC_GENERAL_CONTROL, GENERAL_CONTROL_32BPP);
    isDimmed = true;
}

bool isScreenDimmed(void) {
    return isDimmed;
}

void keepScreenOn(void) {
    idleStart = getMS();
    if (isDimmed) {
        loadPalette(1);
        gpuWrite(PRAMDAC_GENERAL_CONTROL, oldControl);
        ignorePressedButtons();
        isDimmed = false;
    }
}

void updateScreenSaver(void) {
    const uint32_t now     = getMS();
    const bool     wasBusy = now - lastUpdate > BUSY_MS;

    lastUpdate             = now;
    if (isAnythingPressed()) {
        keepScreenOn();
    } else if (isDimmed == false) {
        if (wasBusy || xblastSettings.OSsettings.screenSaver == 0) { // Busy: the user may be waiting for the result
            idleStart = now;
        } else if (now - idleStart >= SCREEN_SAVER_DELAY_MS) {
            dimScreen();
        }
    }
}
