// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef DRIVERS_PCI_PCI_H_
#define DRIVERS_PCI_PCI_H_

#include <stdint.h>

void     BootPciPeripheralInitialization(void);
void     BootAGPBUSInitialization(void);
void     BootDetectMemorySize(void);

void     PciWriteByte(uint32_t bus, uint32_t dev, uint32_t func,
                      uint32_t reg_off, uint8_t byteval);
uint8_t  PciReadByte(uint32_t bus, uint32_t dev, uint32_t func, uint32_t reg_off);
uint32_t PciWriteDword(uint32_t bus, uint32_t dev, uint32_t func, uint32_t reg_off, uint32_t dw);
uint32_t PciReadDword(uint32_t bus, uint32_t dev, uint32_t func, uint32_t reg_off);

#endif /* DRIVERS_PCI_PCI_H_ */
