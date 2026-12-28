/**
 * Status messages and LED patterns, from the Gentoox loader.
 * Copyright (C) Thomas "ShALLaX" Pedley (gentoox@shallax.com)
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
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
