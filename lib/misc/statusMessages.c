// SPDX-License-Identifier: GPL-2.0-or-later

/**
 * Status messages and LED patterns, from the Gentoox loader.
 * Copyright (C) Thomas "ShALLaX" Pedley (gentoox@shallax.com)
 */

#include "statusMessages.h"
#include "BootVideo.h"
#include "LED.h"
#include "drivers/video/ScreenSaver.h"
#include "lib/misc/print.h"
#include "lib/time/timeManagement.h"
#include "video.h"

static void errorLED(void) {
    setLED("rxxx");
}

void busyLED(void) {
    setLED("rgog");
}

void inputLED(void) {
    setLED("oxox");
}

void dots(void) {
    wait_ms(100);
    printk(".");
    wait_ms(100);
    printk(".");
    wait_ms(100);
    printk(".");
    wait_ms(100);
}

void printErrorMark(void) {
    textColor = getTheme()->dimText;
    printk("\t[ ");
    textColor = getTheme()->bad;
    printk("!!");
    textColor = getTheme()->dimText;
    printk(" ]");
    errorLED();
}

void printWarningMark(void) {
    textColor = getTheme()->dimText;
    printk("\t[ ");
    textColor = getTheme()->warning;
    printk("!!");
    textColor = getTheme()->dimText;
    printk(" ]\n");
    errorLED();
}

void printSuccessMark(void) {
    textColor = getTheme()->dimText;
    printk("\t[ ");
    textColor = getTheme()->good;
    printk("ok");
    textColor = getTheme()->dimText;
    printk(" ]\n");
}

void stopWithError(const char* format, const char* text) {
    errorLED();
    keepScreenOn();
    BootVideoClearScreen(0, 0xffff);
    textColor = getTheme()->bad;
    centerScreenPrintk(120, "XBlast OS had to stop.\n");
    textColor = getTheme()->text;
    printk("\n");
    printk(format, text);
    printk("\n\nPlease turn the console off, and report this.");
    while (1)
        ;
}
