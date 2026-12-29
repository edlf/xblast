// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef DRIVERS_PCI_PCI_H_
#define DRIVERS_PCI_PCI_H_

#include <stdint.h>

// The devices of the Xbox. Each one only has function 0.
#define BUS_0 0
#define BUS_1 1 // AGP

#define DEV_HOST_BRIDGE 0x00
#define DEV_ISA_BRIDGE  0x01
#define DEV_USB_0       0x02
#define DEV_USB_1       0x03
#define DEV_ETHERNET    0x04
#define DEV_APU         0x05 // Audio processor
#define DEV_AUDIO_CODEC 0x06
#define DEV_IDE         0x09
#define DEV_AGP_BRIDGE  0x1e
#define DEV_GPU         0x00 // On BUS_1

// Registers that every device has
#define PCI_DEVICE_ID     0x00 // The vendor is in the lower half
#define PCI_COMMAND       0x04
#define PCI_REVISION      0x08
#define PCI_LATENCY_TIMER 0x0d
#define PCI_BASE_ADDRESS  0x10 // The first one of 6
#define PCI_INTERRUPT     0x3c

#define PCI_COMMAND_IO         0x01
#define PCI_COMMAND_MEMORY     0x02
#define PCI_COMMAND_BUS_MASTER 0x04

#define HOST_BRIDGE_RAM_LIMIT 0x84 // Highest RAM address the host bridge decodes

// Of the IDE controller. The last byte is for the master, the one before it for the slave.
#define IDE_PIO_TIMING  0x58
#define IDE_UDMA_TIMING 0x60

uint8_t  PciReadByte(uint32_t bus, uint32_t device, uint32_t reg);
void     PciWriteByte(uint32_t bus, uint32_t device, uint32_t reg, uint8_t value);
uint32_t PciReadDword(uint32_t bus, uint32_t device, uint32_t reg);
void     PciWriteDword(uint32_t bus, uint32_t device, uint32_t reg, uint32_t value);

#endif /* DRIVERS_PCI_PCI_H_ */
