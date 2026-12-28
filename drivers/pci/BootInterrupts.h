/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#ifndef DRIVERS_PCI_BOOTINTERRUPTS_H_
#define DRIVERS_PCI_BOOTINTERRUPTS_H_

#include <stdbool.h>
#include <stdint.h>

void                     BootInterruptsWriteIdt(void);

extern volatile uint32_t BIOS_TICK_COUNT; // About 1 per ms

extern volatile uint32_t DVD_TRAY_STATE;
#define DVD_CLOSED  0
#define DVD_CLOSING 1
#define DVD_OPEN    2
#define DVD_OPENING 3

typedef enum {
    ETS_NOTHING = 0,
    ETS_OPEN_OR_OPENING,
    ETS_CLOSING,
    ETS_CLOSED
} TRAY_STATE;

extern volatile TRAY_STATE traystate;
extern volatile bool       isPowerButtonPressed; // Never false again, the power is about to go off

#endif /* DRIVERS_PCI_BOOTINTERRUPTS_H_ */
