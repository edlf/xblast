// SPDX-License-Identifier: GPL-2.0-or-later

// by ozpaulb@hotmail.com 2002-07-14

// Gives the devices of the chipset their addresses and interrupts, and starts the ones that every PC has.
//
// There's no public documentation of the chipset. Many values only come from what the Xbox kernel, its boot loader (2BL)
// or the Linux drivers write, nobody knows what they do. Those are only a number here.

#include "PciSetup.h"
#include "boot.h"
#include "drivers/ethernet/forcedethRegisters.h"
#include "i2c.h"
#include "ioports.h"
#include "lib/time/timeManagement.h"
#include "pci.h"
#include "string.h"
#include <stdbool.h>
#include <stdint.h>

static void setPciBits(uint32_t bus, uint32_t device, uint32_t reg, uint32_t bits) {
    PciWriteDword(bus, device, reg, PciReadDword(bus, device, reg) | bits);
}

static void setLowerPciHalf(uint32_t bus, uint32_t device, uint32_t reg, uint16_t value) {
    PciWriteDword(bus, device, reg, (PciReadDword(bus, device, reg) & 0xffff0000) | value);
}

static void enableDevice(uint32_t bus, uint32_t device) {
    setPciBits(bus, device, PCI_COMMAND, PCI_COMMAND_IO | PCI_COMMAND_MEMORY | PCI_COMMAND_BUS_MASTER);
}

// Keeps the other half of the register
static void setInterrupt(uint32_t bus, uint32_t device, uint16_t interrupt) {
    setLowerPciHalf(bus, device, PCI_INTERRUPT, interrupt);
}

// The base addresses of a device. The lowest bit is set if it's a port instead of a memory address.
#define PORT_ADDRESS(port) ((port) | 1)

static void setBaseAddress(uint32_t device, int index, uint32_t address) {
    PciWriteDword(BUS_0, device, PCI_BASE_ADDRESS + index * 4, address);
}

// Serial port. It's in a Super I/O chip on the LPC bus, that normal consoles don't have.

#define LPC_INDEX_PORT 0x2E
#define LPC_DATA_PORT  0x2F

#define LPC_CONFIGURATION_START 0x55 // Written like the number of a register
#define LPC_CONFIGURATION_END   0xAA

// Registers of the chip. All of them after the first one are of the selected device.
#define LPC_DEVICE    0x07
#define LPC_ENABLE    0x30
#define LPC_PORT_HIGH 0x60
#define LPC_PORT_LOW  0x61
#define LPC_INTERRUPT 0x70

#define LPC_DEVICE_SERIAL 0x04

#define SERIAL_PORT 0x3F8
#define SERIAL_IRQ  4

static void lpcSelect(const uint8_t reg) {
    IoOutputByte(LPC_INDEX_PORT, reg);
}

static uint8_t lpcRead(const uint8_t reg) {
    lpcSelect(reg);
    return IoInputByte(LPC_DATA_PORT);
}

static void lpcWrite(const uint8_t reg, const uint8_t value) {
    lpcSelect(reg);
    IoOutputByte(LPC_DATA_PORT, value);
}

static void setupSerialPort(void) {
    lpcWrite(LPC_DEVICE, LPC_DEVICE_SERIAL);
    if (lpcRead(LPC_ENABLE) != 0) {
        return;
    }
    lpcWrite(LPC_PORT_LOW, SERIAL_PORT & 0xFF);
    lpcWrite(LPC_PORT_HIGH, SERIAL_PORT >> 8);
    lpcWrite(LPC_ENABLE, 1);
    lpcWrite(LPC_INTERRUPT, SERIAL_IRQ);
}

// What every PC has

#define PIT_TIMER_0 0x40
#define PIT_TIMER_1 0x41
#define PIT_MODE    0x43

static void setupTimers(void) {
    IoOutputByte(PIT_MODE, 0x36); // Timer 0 (system time): mode 3
    IoOutputByte(PIT_TIMER_0, PIT_TICKS_PER_MS & 0xFF);
    IoOutputByte(PIT_TIMER_0, PIT_TICKS_PER_MS >> 8);
    IoOutputByte(PIT_MODE, 0x54);  // Timer 1 (ISA refresh): mode 2
    IoOutputByte(PIT_TIMER_1, 18); // 62.5kHz (1.125MHz / 18)
}

// ISA DMA. There are two controllers with 4 channels each. The ports of the second one are 2 apart.
#define DMA1_FIRST_CHANNEL_PORT 0x00
#define DMA1_LAST_CHANNEL_PORT  0x07
#define DMA1_COMMAND            0x08
#define DMA1_MODE               0x0B
#define DMA1_ENABLE_CHANNELS    0x0E // All of them, with any value

#define DMA2_FIRST_CHANNEL_PORT 0xC0
#define DMA2_LAST_CHANNEL_PORT  0xCE
#define DMA2_COMMAND            0xD0
#define DMA2_CHANNEL_MASK       0xD4 // The number of a channel enables it, plus 4 disables it
#define DMA2_MODE               0xD6

static void setupDMA(void) {
    // The address and the length of each channel. They have 16 bits, written one half after the other.
    for (int port = DMA1_FIRST_CHANNEL_PORT; port <= DMA1_LAST_CHANNEL_PORT; port++) {
        IoOutputByte(port, 0);
        IoOutputByte(port, 0);
    }
    for (int channel = 0; channel < 4; channel++) {
        IoOutputByte(DMA1_MODE, 0x40 | channel); // Single mode, verify transfer
    }
    IoOutputByte(DMA1_COMMAND, 0); // Enable the controller

    for (int port = DMA2_FIRST_CHANNEL_PORT; port <= DMA2_LAST_CHANNEL_PORT; port += 2) {
        IoOutputByte(port, 0);
        IoOutputByte(port, 0);
    }
    for (int channel = 0; channel < 4; channel++) {
        IoOutputByte(DMA2_MODE, 0xC0 | channel); // Cascade mode
    }
    IoOutputByte(DMA2_COMMAND, 0); // Enable the controller

    IoOutputByte(DMA1_ENABLE_CHANNELS, 0);
    IoOutputByte(DMA2_CHANNEL_MASK, 0); // Enable channel 0, the first controller is connected to it
}

// Real time clock

#define RTC_INDEX_PORT 0x70
#define RTC_DATA_PORT  0x71

#define RTC_REG_A 0x0A
#define RTC_REG_B 0x0B
#define RTC_REG_C 0x0C

#define RTC_A_32KHZ_CLOCK 0x20
#define RTC_A_RATE_1024HZ 0x06
#define RTC_B_24H         0x02

static uint8_t rtcRead(const uint8_t reg) {
    IoOutputByte(RTC_INDEX_PORT, reg);
    return IoInputByte(RTC_DATA_PORT);
}

static void rtcWrite(const uint8_t reg, const uint8_t value) {
    IoOutputByte(RTC_INDEX_PORT, reg);
    IoOutputByte(RTC_DATA_PORT, value);
}

static void setupClock(void) {
    rtcWrite(RTC_REG_B, RTC_B_24H);
    rtcWrite(RTC_REG_A, RTC_A_32KHZ_CLOCK | RTC_A_RATE_1024HZ);
    rtcRead(RTC_REG_C); // Clears its interrupts
}

// Power management. The names are the ones of the AMD-766, that has the same registers. More are in PciSetup.h.

#define PM_ENABLE_1        0x8002
#define PM_CONTROL         0x8004
#define PM_ENABLE_2        0x8022
#define PM_GLOBAL_STATUS   0x8028
#define PM_INACTIVITY_IRQS 0x80b4

#define PM_ENABLE_1_TIMER 0x01
#define PM_CONTROL_SCI    0x01

// The SMC uses the EXTSMI pin to tell that something happened. Makes the interrupt controller get it.
static void setupSMCInterrupt(void) {
    IoOutputByte(PM_PIN(14), PM_PIN_USE_FUNCTION); // RI
    IoOutputByte(PM_PIN(0), PM_PIN_USE_FUNCTION);  // SMBus clock
    IoOutputByte(PM_CONTROL, IoInputByte(PM_CONTROL) | PM_CONTROL_SCI);

    // Written like the Xbox kernel does. The second one is the upper half: it enables EXTSMI, the first one is reserved.
    IoOutputWord(PM_ENABLE_2, IoInputByte(PM_ENABLE_2) | 0x02);
    IoOutputWord(PM_ENABLE_2 + 1, IoInputByte(PM_ENABLE_2 + 1) | 0x02);

    IoOutputByte(PM_ENABLE_1, IoInputByte(PM_ENABLE_1) | PM_ENABLE_1_TIMER);
    IoOutputWord(PM_GLOBAL_STATUS, IoInputByte(PM_GLOBAL_STATUS) | 0x01); // From the kernel, but this bit is read only
}

static void setupPowerManagementPins(void) {
    IoOutputDword(PM_INACTIVITY_IRQS, 0xffff);                                // Any interrupt restarts the inactivity timer
    IoOutputByte(PM_PIN(12), PM_PIN_USE_FUNCTION);                            // EXTSMI
    IoOutputByte(PM_PIN(13), PM_PIN_USE_FUNCTION);                            // PRDY
    IoOutputByte(PM_PIN(15), PM_PIN_USE_FUNCTION);                            // 32KHz clock
    IoOutputWord(PM_STATUS_2, IoInputWord(PM_STATUS_2) | PM_STATUS_2_EXTSMI); // Forget the ones from before
}

// PCI devices

static void setupHostBridge(void) {
    if (PciReadByte(BUS_0, DEV_ISA_BRIDGE, PCI_REVISION) >= 0xd1) {
        PciWriteDword(BUS_0, DEV_ISA_BRIDGE, 0xc8, 0x8f00); // From the 2BL of the 1.1
    }
    PciWriteDword(BUS_0, DEV_HOST_BRIDGE, HOST_BRIDGE_AGP_COMMAND, AGP_ENABLE | AGP_FAST_WRITES | AGP_RATE_4X);
    PciWriteDword(BUS_0, DEV_HOST_BRIDGE, HOST_BRIDGE_AGP_STATUS, 0x80000000); // Was meant to get single writes on the TSOP. Read only in the AGP standard.
    PciWriteByte(BUS_0, DEV_HOST_BRIDGE, HOST_BRIDGE_RAM_LIMIT + 3, 3);        // The highest byte, 64MB. From the kernel.
    PciWriteByte(BUS_0, DEV_HOST_BRIDGE, PCI_DEVICE_ID, 0x42);                 // From Xbeboot
}

static void setupISABridge(void) {
    PciWriteDword(BUS_0, DEV_ISA_BRIDGE, ISA_BRIDGE_DEVICE_IRQS, 0x0e065491);
    PciWriteByte(BUS_0, DEV_ISA_BRIDGE, ISA_BRIDGE_PCI_IRQS + 2, 3);      // The video. From the kernel.
    PciWriteDword(BUS_0, DEV_ISA_BRIDGE, ISA_BRIDGE_PM_IRQS, 0x00000b0c); // 12 for the SMC, 11 for the SMBus
    PciWriteByte(BUS_0, DEV_ISA_BRIDGE, 0x81, PciReadByte(BUS_0, DEV_ISA_BRIDGE, 0x81) | 8);
    PciWriteDword(BUS_0, DEV_ISA_BRIDGE, 0x4c, 0x000f0000); // May enable the real time clock
}

// Has the same registers as the IDE controller of the AMD-766, but 0x10 further. The names are from there.
#define IDE_PROGRAMMING_INTERFACE 0x08 // With the revision
#define IDE_CONFIGURATION         0x50

static void setupIDE(void) {
    setPciBits(BUS_0, DEV_IDE, PCI_COMMAND, PCI_COMMAND_IO | PCI_COMMAND_BUS_MASTER);
    // Both channels in compatibility mode
    PciWriteDword(BUS_0, DEV_IDE, IDE_PROGRAMMING_INTERFACE, PciReadDword(BUS_0, DEV_IDE, IDE_PROGRAMMING_INTERFACE) & 0xfffffaff);
    setBaseAddress(DEV_IDE, 0, 0x2f0);                // Commands
    setBaseAddress(DEV_IDE, 1, 0x4f6);                // Control
    setBaseAddress(DEV_IDE, 4, PORT_ADDRESS(0xff60)); // Bus master
    // Enables the first channel, with its buffers for reading and writing. These need 32 bit accesses.
    PciWriteDword(BUS_0, DEV_IDE, IDE_CONFIGURATION, 0x0000C002);
    PciWriteDword(BUS_0, DEV_IDE, IDE_PIO_TIMING, 0x20202020);  // PIO mode 4
    PciWriteDword(BUS_0, DEV_IDE, IDE_UDMA_TIMING, 0xC0C0C0C0); // UDMA2. BootIde.c changes it to test other modes.
}

static void setupEthernet(void) {
    enableDevice(BUS_0, DEV_ETHERNET);
    setBaseAddress(DEV_ETHERNET, 0, NIC_BASE);
    setBaseAddress(DEV_ETHERNET, 1, PORT_ADDRESS(0xe000));
    setInterrupt(BUS_0, DEV_ETHERNET, 4);
}

static void setupUSB(void) {
    enableDevice(BUS_0, DEV_USB_0);
    setBaseAddress(DEV_USB_0, 0, 0xfed00000);
    setInterrupt(BUS_0, DEV_USB_0, 1);
    PciWriteDword(BUS_0, DEV_USB_0, USB_PORTS, 0x0000000f);

    enableDevice(BUS_0, DEV_USB_1);
    setBaseAddress(DEV_USB_1, 0, 0xfed08000);
    setInterrupt(BUS_0, DEV_USB_1, 9);
    PciWriteDword(BUS_0, DEV_USB_1, USB_PORTS, 0x00000030);
}

static void setupAudio(void) {
    enableDevice(BUS_0, DEV_AUDIO_CODEC);
    setLowerPciHalf(BUS_0, DEV_AUDIO_CODEC, PCI_BASE_ADDRESS, PORT_ADDRESS(0xd000));     // Mixer
    setLowerPciHalf(BUS_0, DEV_AUDIO_CODEC, PCI_BASE_ADDRESS + 4, PORT_ADDRESS(0xd200)); // Bus master
    setBaseAddress(DEV_AUDIO_CODEC, 2, 0xfec00000);

    // From a working Linux driver
    PciWriteDword(BUS_0, DEV_AUDIO_CODEC, PCI_REVISION, 0x040100b1);
    PciWriteDword(BUS_0, DEV_AUDIO_CODEC, PCI_CACHE_LINE, 0x00800000);
    PciWriteDword(BUS_0, DEV_AUDIO_CODEC, PCI_INTERRUPT, 0x05020106);
    PciWriteDword(BUS_0, DEV_AUDIO_CODEC, AUDIO_POWER_CAPABILITY, 0x00020001);
    PciWriteDword(BUS_0, DEV_AUDIO_CODEC, 0x4c, 0x00000107);

    enableDevice(BUS_0, DEV_APU);
    setInterrupt(BUS_0, DEV_APU, 5);
    setBaseAddress(DEV_APU, 0, 0xfe800000);
}

static void setupAGPBridge(void) {
    enableDevice(BUS_0, DEV_AGP_BRIDGE);
    PciWriteDword(BUS_0, DEV_AGP_BRIDGE, PCI_BRIDGE_BUSES, PciReadDword(BUS_0, DEV_AGP_BRIDGE, PCI_BRIDGE_BUSES) & 0xffffff00);
    PciWriteDword(BUS_0, DEV_AGP_BRIDGE, PCI_INTERRUPT, 7); // For the video

    // What these have when XBlast OS starts from a modchip, for when it starts as an XBE. They control the requests for
    // areas of the memory. The names are the ones of the PCI standard, but not all of the values make sense for them.
    PciWriteDword(BUS_0, DEV_AGP_BRIDGE, PCI_CACHE_LINE, 0xff019ee7);
    PciWriteDword(BUS_0, DEV_AGP_BRIDGE, PCI_BASE_ADDRESS, 0xbcfaf7e7);
    PciWriteDword(BUS_0, DEV_AGP_BRIDGE, PCI_BASE_ADDRESS + 4, 0x0101fafa);
    PciWriteDword(BUS_0, DEV_AGP_BRIDGE, PCI_BRIDGE_PORTS, 0x02a000f0); // May be the address of the video
    PciWriteDword(BUS_0, DEV_AGP_BRIDGE, PCI_BRIDGE_MEMORY, 0xfdf0fd00);
    PciWriteDword(BUS_0, DEV_AGP_BRIDGE, PCI_BRIDGE_PREFETCH_MEMORY, 0xf7f0f000);
    PciWriteDword(BUS_0, DEV_AGP_BRIDGE, PCI_BRIDGE_PREFETCH_START, 0x8e7ffcff);
    PciWriteDword(BUS_0, DEV_AGP_BRIDGE, PCI_BRIDGE_PREFETCH_END, 0xf8bfef87);
    PciWriteDword(BUS_0, DEV_AGP_BRIDGE, PCI_BRIDGE_PORTS_HIGH, 0xdf758fa3);
    PciWriteDword(BUS_0, DEV_AGP_BRIDGE, PCI_BRIDGE_ROM, 0xb785fccc);
}

static void setupGPU(void) {
    enableDevice(BUS_1, DEV_GPU);
    setInterrupt(BUS_1, DEV_GPU, 0x0103);
    PciWriteDword(BUS_1, DEV_GPU, GPU_AGP_COMMAND, AGP_ENABLE | AGP_FAST_WRITES | AGP_RATE_4X);

    // Same as in setupAGPBridge()
    PciWriteDword(BUS_1, DEV_GPU, PCI_CACHE_LINE, 0x00);
    PciWriteDword(BUS_1, DEV_GPU, PCI_BASE_ADDRESS + 8, 0x08);
}

void BootPciPeripheralInitialization(void) {
    __asm__ __volatile__("cli");

    setupHostBridge();

    lpcSelect(LPC_CONFIGURATION_START);
    lpcSelect(0x26); // Nothing is written to it
    IoOutputByte(SYSTEM_CONTROL_PORT, 0xff);
    IoOutputByte(SYSTEM_CONTROL_PORT_2, 0x01);
    IoOutputByte(RESET_PORT, 0x00);

    setupTimers();
    setupDMA();
    setupClock();
    setupSMCInterrupt();
    smcWrite(SMC_REG_AUDIO, 0); // Allow audio

    setupISABridge();
    setupIDE();
    setupEthernet();
    setupUSB();
    setupAudio();
    PciWriteDword(BUS_0, DEV_ISA_BRIDGE, ISA_BRIDGE_DEVICES, (PciReadDword(BUS_0, DEV_ISA_BRIDGE, ISA_BRIDGE_DEVICES) & 0xfbffffff) | 0x08000000);
    setupPowerManagementPins();
    setupAGPBridge();
    setupGPU();

    setupSerialPort();
    lpcSelect(LPC_CONFIGURATION_END);
}

void BootAGPBUSInitialization(void) {
    setPciBits(BUS_0, DEV_ISA_BRIDGE, ISA_BRIDGE_LINK, 0x88000000);
    setPciBits(BUS_0, DEV_HOST_BRIDGE, HOST_BRIDGE_LINK, 0x88000000);

    const uint32_t value = PciReadDword(BUS_0, DEV_HOST_BRIDGE, HOST_BRIDGE_HALT_TIMING);
    PciWriteDword(BUS_0, DEV_HOST_BRIDGE, HOST_BRIDGE_HALT_TIMING, value & 0xFFFFFFFE);
    PciWriteDword(BUS_0, DEV_HOST_BRIDGE, HOST_BRIDGE_HALT_TIMING, value);

    PciWriteDword(BUS_0, DEV_HOST_BRIDGE, HOST_BRIDGE_AGP_MEMORY, AGP_MEMORY_TRANSLATION);
}

// RAM size

#define MB              (1024 * 1024)
#define TESTED_RAM_SIZE 512

static bool hasPattern(const void* address, uint8_t pattern) {
    uint8_t expected[TESTED_RAM_SIZE];

    memset(expected, pattern, sizeof(expected));
    return memcmp(address, expected, sizeof(expected)) == 0;
}

static bool keepsPattern(void* address, uint8_t pattern) {
    memset(address, pattern, TESTED_RAM_SIZE);
    asm volatile("wbinvd\n"); // Or it would only be read from the cache
    return hasPattern(address, pattern);
}

static bool hasRamAt(uint32_t address) {
    void* const ram       = (void*)address;
    const void* lowestRam = (void*)0;

    // Without RAM there, it can be the same as the lowest one
    return keepsPattern(ram, 0xAA) && keepsPattern(ram, 0x55) && hasPattern(lowestRam, 0x55) == false;
}

void BootDetectMemorySize(void) {
    PciWriteDword(BUS_0, DEV_HOST_BRIDGE, HOST_BRIDGE_RAM_LIMIT, 256 * MB - 1); // Or it couldn't be tested

    xbox_ram = 64;
    if (hasRamAt(64 * MB)) {
        xbox_ram = 128;
    }
    if (hasRamAt(128 * MB)) {
        xbox_ram = 256;
    }

    PciWriteDword(BUS_0, DEV_HOST_BRIDGE, HOST_BRIDGE_RAM_LIMIT, xbox_ram * MB - 1);
}
