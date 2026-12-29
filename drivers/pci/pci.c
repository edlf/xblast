// SPDX-License-Identifier: GPL-2.0-or-later

// by ozpaulb@hotmail.com 2002-07-14

#include "pci.h"
#include "ioports.h"

#define PCI_ADDRESS_PORT 0xcf8
#define PCI_DATA_PORT    0xcfc

// The 4 bytes that hold this register can then be accessed at PCI_DATA_PORT
static void selectRegister(uint32_t bus, uint32_t device, uint32_t reg) {
    IoOutputDword(PCI_ADDRESS_PORT, 0x80000000 | (bus << 16) | (device << 11) | (reg & 0xFC));
}

uint8_t PciReadByte(uint32_t bus, uint32_t device, uint32_t reg) {
    selectRegister(bus, device, reg);
    return IoInputByte(PCI_DATA_PORT + (reg & 3));
}

void PciWriteByte(uint32_t bus, uint32_t device, uint32_t reg, uint8_t value) {
    selectRegister(bus, device, reg);
    IoOutputByte(PCI_DATA_PORT + (reg & 3), value);
}

uint32_t PciReadDword(uint32_t bus, uint32_t device, uint32_t reg) {
    selectRegister(bus, device, reg);
    return IoInputDword(PCI_DATA_PORT);
}

void PciWriteDword(uint32_t bus, uint32_t device, uint32_t reg, uint32_t value) {
    selectRegister(bus, device, reg);
    IoOutputDword(PCI_DATA_PORT, value);
}
