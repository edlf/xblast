// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef DRIVERS_PCI_PCISETUP_H_
#define DRIVERS_PCI_PCISETUP_H_

void BootPciPeripheralInitialization(void); // Also turns the interrupts off
void BootAGPBUSInitialization(void);
void BootDetectMemorySize(void); // Sets xbox_ram

#endif /* DRIVERS_PCI_PCISETUP_H_ */
