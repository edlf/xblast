// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef DRIVERS_PCI_PCISETUP_H_
#define DRIVERS_PCI_PCISETUP_H_

// Ports that tell why the power management raised an interrupt. Writing back the bits that are set clears them.
#define PM_STATUS_1 0x8000
#define PM_STATUS_2 0x8020

#define PM_STATUS_2_EXTSMI 0x200 // The pin of the SMC

void BootPciPeripheralInitialization(void); // Also turns the interrupts off
void BootAGPBUSInitialization(void);
void BootDetectMemorySize(void); // Sets xbox_ram

#endif /* DRIVERS_PCI_PCISETUP_H_ */
