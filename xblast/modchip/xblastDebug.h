// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * xblastDebug.h
 *
 *  Created on: Aug 16, 2016
 *      Author: bennyboy
 */

#ifndef XBLASTDEBUG_H_
#define XBLASTDEBUG_H_

#ifdef SPITRACE
// The messages go to the serial port of a Super I/O chip. Without one, to the Arduino (see Arduino_debugger) on the SPI pins.
#define DEBUG_FORCE_ARDUINO 0 // 1 = always to the Arduino

// What to show
#define DEBUG_ALWAYS_SHOW    1
#define DEBUG_BOOT_LOG       0
#define DEBUG_FLASH_DRIVER   0
#define DEBUG_FLASH_LOWLEVEL 0
#define DEBUG_FLASH_UI       0
#define DEBUG_EXCEPTIONS     0
#define DEBUG_IDE_DRIVER     0
#define DEBUG_VIDEO_DRIVER   0
#define DEBUG_EEPROM_DRIVER  0
#define DEBUG_LWIP           0
#define DEBUG_ETHERNET       0
#define DEBUG_HW_ID          0
#define DEBUG_GENERAL_UI     0
#define DEBUG_MISC           0
#define DEBUG_USB            0 // Also the descriptors of each device and the state of the controller

extern void printTextSPI(const char* functionName, const char* buffer, ...) __attribute__((format(printf, 2, 3)));
#define debugSPIPrint(activate, ...)               \
    do {                                           \
        if (activate) {                            \
            printTextSPI(__func__, ##__VA_ARGS__); \
        }                                          \
    } while (0)
#define lwipSPIPrint(...)                      \
    do {                                       \
        printTextSPI(__func__, ##__VA_ARGS__); \
    } while (0)
#else
#define debugSPIPrint(...)
#endif

#ifdef SPI_INT_TRACE
#define debugSPIPrintInt(...) printTextSPI(__func__, ##__VA_ARGS__)
#else
#define debugSPIPrintInt(...)
#endif

#endif /* XBLASTDEBUG_H_ */
