// SPDX-License-Identifier: GPL-2.0-or-later

/**
 * Status messages and LED patterns, from the Gentoox loader.
 * Copyright (C) Thomas "ShALLaX" Pedley (gentoox@shallax.com)
 */

#include "BootVideo.h"
#include "LED.h"
#include "lib/cromwell/cromString.h"
#include "lib/time/timeManagement.h"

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

void cromwellError(void) {
    VIDEO_ATTR = COLOR_LIGHT_GRAY;
    printk("\t[ ");
    VIDEO_ATTR = COLOR_RED;
    printk("!!");
    VIDEO_ATTR = COLOR_LIGHT_GRAY;
    printk(" ]");
    errorLED();
}

void cromwellWarning(void) {
    VIDEO_ATTR = COLOR_LIGHT_GRAY;
    printk("\t[ ");
    VIDEO_ATTR = COLOR_ORANGE;
    printk("!!");
    VIDEO_ATTR = COLOR_LIGHT_GRAY;
    printk(" ]\n");
    errorLED();
}

void cromwellSuccess(void) {
    VIDEO_ATTR = COLOR_LIGHT_GRAY;
    printk("\t[ ");
    VIDEO_ATTR = COLOR_GREEN;
    printk("ok");
    VIDEO_ATTR = COLOR_LIGHT_GRAY;
    printk(" ]\n");
}
