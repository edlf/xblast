// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef DRIVERS_PCI_PCI_H_
#define DRIVERS_PCI_PCI_H_

#ifndef __ASSEMBLER__
#include <stdint.h>
#endif

// The devices of the Xbox. The functions below only use function 0 of each one.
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

// Only the X-codes use other functions
#define FUNCTION_DRAM  3 // Of DEV_HOST_BRIDGE: the memory controller
#define FUNCTION_SMBUS 1 // Of DEV_ISA_BRIDGE, see i2cRegisters.h

// What selects a register, for the hardware and the X-codes
#define PCI_ADDRESS(bus, device, function, reg) (0x80000000 | ((bus) << 16) | ((device) << 11) | ((function) << 8) | (reg))

// Registers that every device has
#define PCI_DEVICE_ID     0x00 // The vendor is in the lower half
#define PCI_COMMAND       0x04
#define PCI_REVISION      0x08
#define PCI_CACHE_LINE    0x0c
#define PCI_LATENCY_TIMER 0x0d
#define PCI_BASE_ADDRESS  0x10 // The first one of 6
#define PCI_INTERRUPT     0x3c

#define PCI_COMMAND_IO         0x01
#define PCI_COMMAND_MEMORY     0x02
#define PCI_COMMAND_BUS_MASTER 0x04

// Registers of bridges, from the PCI standard. For the ranges, the upper half is the end and the lower half the start.
#define PCI_BRIDGE_BUSES           0x18 // From the lowest byte: the bus it is on, the one behind it, the last one behind it
#define PCI_BRIDGE_PORTS           0x1c // Ports of the devices behind it. Its upper half is a status.
#define PCI_BRIDGE_MEMORY          0x20 // Addresses of the devices behind it
#define PCI_BRIDGE_PREFETCH_MEMORY 0x24 // Same, for memory that can be read in advance
#define PCI_BRIDGE_PREFETCH_START  0x28 // Upper 32 bits, for addresses of 64 bits
#define PCI_BRIDGE_PREFETCH_END    0x2c // Same
#define PCI_BRIDGE_PORTS_HIGH      0x30 // Upper 16 bits of both ports
#define PCI_BRIDGE_ROM             0x38

// There's no public documentation of the chipset. These are from the PCI, AGP and HyperTransport standards, with the register
// dumps of https://xboxdevwiki.net/PCI, from the Linux drivers of similar chipsets, and from xemu (hw/xbox/xbox_pci.c).
#define HOST_BRIDGE_AGP_STATUS  0x44 // What it can do
#define HOST_BRIDGE_AGP_COMMAND 0x48 // AGP_ bits
#define HOST_BRIDGE_LINK        0x64 // HyperTransport link to the ISA bridge: control, and configuration in the upper half
#define HOST_BRIDGE_HALT_TIMING 0x6c // Not confirmed: on the nForce2, how the CPU is disconnected when it halts
#define HOST_BRIDGE_AGP_MEMORY  0x80 // Size of the AGP memory, and AGP_MEMORY_TRANSLATION
#define HOST_BRIDGE_RAM_LIMIT   0x84 // Highest RAM address the host bridge decodes

#define AGP_MEMORY_TRANSLATION 0x100 // Uses the table with the addresses of its pages (GART)

#define DRAM_PLL 0x6c // Of FUNCTION_DRAM: clock of the RAM and the front side bus

#define GPU_AGP_COMMAND 0x4c // Same as HOST_BRIDGE_AGP_COMMAND, both sides need the same settings

// HOST_BRIDGE_AGP_COMMAND and GPU_AGP_COMMAND
#define AGP_RATE_4X     0x004
#define AGP_FAST_WRITES 0x010
#define AGP_ENABLE      0x100

#define ISA_BRIDGE_LINK        0x54 // The other end of HOST_BRIDGE_LINK
#define ISA_BRIDGE_PM_IRQS     0x64 // One byte each: power management, SMBus
#define ISA_BRIDGE_PCI_IRQS    0x68 // One byte for each of the 4 interrupt lines. The third one is for the video.
#define ISA_BRIDGE_DEVICE_IRQS 0x6c // 4 bits each, from the lowest: USB 0, USB 1, network, APU, audio codec, none, IDE, none
#define ISA_BRIDGE_BOOT_ROM    0x80 // Bit 1 hides the ROM of the MCPX (OXOS, xemu). The other bits are unknown.
#define ISA_BRIDGE_PM_PORTS    0x84 // Where the power management ports are. Before the 1.1, PCI_BASE_ADDRESS sets it.
#define ISA_BRIDGE_DEVICES     0x8c // Enables the IDE controller and the network card

#define USB_PORTS 0x50 // Not confirmed: which ports the controller has, one bit each. No port is on both controllers.

#define AUDIO_POWER_CAPABILITY 0x44 // Standard header of the power management registers
#define AUDIO_CONTROL          0x4c // The name is ours. Bit 24 enables the S/PDIF interrupt (Linux driver of the nForce).

// Of the IDE controller. The last byte is for the master, the one before it for the slave.
#define IDE_PIO_TIMING  0x58
#define IDE_UDMA_TIMING 0x60

#ifndef __ASSEMBLER__

uint8_t  PciReadByte(uint32_t bus, uint32_t device, uint32_t reg);
void     PciWriteByte(uint32_t bus, uint32_t device, uint32_t reg, uint8_t value);
uint32_t PciReadDword(uint32_t bus, uint32_t device, uint32_t reg);
void     PciWriteDword(uint32_t bus, uint32_t device, uint32_t reg, uint32_t value);

#endif // __ASSEMBLER__

#endif /* DRIVERS_PCI_PCI_H_ */
