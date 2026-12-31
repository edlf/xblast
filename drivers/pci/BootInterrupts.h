// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef DRIVERS_PCI_BOOTINTERRUPTS_H_
#define DRIVERS_PCI_BOOTINTERRUPTS_H_

#include <stdbool.h>
#include <stdint.h>

// Of the master interrupt controller. A bit for each of its 8 IRQs, the ones that are 1 have to wait.
#define PIC1_DATA 0x21

#define IRQ_USB1 1 // The controller at 0xfed00000

// Same for the slave, that has the IRQs from 8. The I2C code needs it.
#define PIC2_DATA 0xa1
#define IRQ_SMC   12

void                     BootInterruptsWriteIdt(void);

extern volatile uint32_t msCount; // Milliseconds since the interrupts were set up

typedef enum {
    TRAY_NO_EVENT, // Since we started
    TRAY_OPEN_OR_OPENING,
    TRAY_CLOSING,
    TRAY_CLOSED
} TRAY_STATE;

extern volatile TRAY_STATE trayState;
extern volatile bool       isPowerButtonPressed; // Never false again, the power is about to go off
extern volatile bool       isHardwareReady;      // The interrupts of USB and IDE are ignored until then

#endif /* DRIVERS_PCI_BOOTINTERRUPTS_H_ */
