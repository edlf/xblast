// SPDX-License-Identifier: GPL-2.0-or-later

////////////////////// compile-time options ////////////////////////////////

#define PROG_NAME "XBlast OS"

// XBlast OS version number
#define VERSION "0.70"

// selects between the supported video modes, see BootVideo.h for those available
// #define VIDEO_PREFERRED_MODE VIDEO_MODE_800x600
#define VIDEO_PREFERRED_MODE VIDEO_MODE_640x480

// Comment to test without actually flashing
#define FLASH

// Time to wait in seconds before auto-selecting default boot item
#define BOOT_TIMEWAIT 0

#undef DEBUG_MODE
