// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef SIMULATOR_SHARED_H_
#define SIMULATOR_SHARED_H_

#include <stdint.h>

// XBlast OS only works as a 32-bit program, but SDL2 is usually only there for 64-bit ones. So there are two programs:
// window.c starts the other one, and both have this in their memory. It has to be the same for both.

#define PICTURE_SIZE (4 * 1024 * 1024) // Same as FB_SIZE
#define LCD_LINES    4
#define LCD_LENGTH   20
#define REPORT_COUNT 64

typedef struct {
    // The options
    uint32_t          modchip;       // MODCHIP_ID_
    uint32_t          revision;      // XboxMotherboardRevision
    uint32_t          avPack;        // What the SMC returns for the cable
    uint32_t          ramSize;       // In MB
    uint32_t          isXBE;         // Started from the XBE, instead of the flash
    uint32_t          isNew;         // Forgets what was saved
    uint32_t          isUnformatted; // A new hard drive stays empty

    // From the window
    volatile uint32_t isClosing;
    volatile uint32_t reportCount;              // Since the start
    uint8_t           reports[REPORT_COUNT][8]; // The same as from a USB keyboard, the oldest ones are overwritten

    // From XBlast OS
    volatile uint32_t width, height; // 0 until there's a picture
    volatile uint32_t isScreenSaver; // Shows its picture instead of the normal one
    volatile uint32_t ledSequence;   // 4 steps, red in the upper half and green in the lower half
    volatile uint32_t lcdLines;      // 0 if it's off
    volatile uint32_t lcdLength;
    char              lcd[LCD_LINES][LCD_LENGTH];
    uint32_t          picture[PICTURE_SIZE / 4];
    uint32_t          screenSaver[PICTURE_SIZE / 4];
} Shared;

// How the program of XBlast OS ends
#define EXIT_POWER_OFF 0
#define EXIT_RESET     10

#endif /* SIMULATOR_SHARED_H_ */
