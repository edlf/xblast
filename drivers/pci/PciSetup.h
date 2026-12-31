// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef DRIVERS_PCI_PCISETUP_H_
#define DRIVERS_PCI_PCISETUP_H_

// Ports that tell why the power management raised an interrupt. Writing back the bits that are set clears them.
#define PM_STATUS_1 0x8000
#define PM_STATUS_2 0x8020

#define PM_STATUS_2_EXTSMI 0x200 // The pin of the SMC

// More ports of the power management, see PciSetup.c for the other ones
#define PM_RESUME_ENABLE    0x8026           // What can wake up the system
#define PM_WATCHDOG_CONTROL 0x8049           // Upper half of the TCO control register
#define PM_PIN(pin)         (0x80c0 + (pin)) // Pins above 19 are only there on the AMD-768, the AMD-766 has them elsewhere

#define PM_RESUME_EXTSMI 0x01
#define PM_WATCHDOG_HALT 0x08

// PM_PIN
#define PM_PIN_INPUT        0x00 // Active low
#define PM_PIN_LOW          0x04
#define PM_PIN_HIGH         0x05
#define PM_PIN_USE_FUNCTION 0x08 // Instead of an input or output that is controlled from here

// Standard PC ports
#define SYSTEM_CONTROL_PORT   0x61
#define SYSTEM_CONTROL_PORT_2 0x92
#define RESET_PORT            0xcf9

#ifndef __ASSEMBLER__

void BootPciPeripheralInitialization(void); // Also turns the interrupts off
void BootAGPBUSInitialization(void);
void BootDetectMemorySize(void); // Sets xbox_ram

#endif // __ASSEMBLER__

#endif /* DRIVERS_PCI_PCISETUP_H_ */
