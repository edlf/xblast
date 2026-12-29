// SPDX-License-Identifier: GPL-2.0-or-later

/**************************************************************************
 *    forcedeth.c -- Etherboot device driver for the NVIDIA nForce
 *			media access controllers.
 *
 * Note: This driver is based on the Linux driver that was based on
 *      a cleanroom reimplementation which was based on reverse
 *      engineered documentation written by Carl-Daniel Hailfinger
 *      and Andrew de Quincey. It's neither supported nor endorsed
 *      by NVIDIA Corp. Use at your own risk.
 *
 *    Written 2004 by Timothy Legge <tlegge@rogers.com>
 *
 *    Portions of this code based on:
 *		forcedeth: Ethernet driver for NVIDIA nForce media access controllers:
 *
 *	(C) 2003 Manfred Spraul
 *		See Linux Driver for full information
 *
 *	Linux Driver Version 0.22, 19 Jan 2004
 *
 *
 *    REVISION HISTORY:
 *    ================
 *    v1.0	01-31-2004	timlegge	Initial port of Linux driver
 *    v1.1	02-03-2004	timlegge	Large Clean up, first release
 *
 ***************************************************************************/

#include "forcedeth.h"
#include "consts.h"
#include "forcedethRegisters.h"
#include "ioports.h"
#include "lib/cromwell/cromString.h"
#include "lib/time/timeManagement.h"
#include "pci.h"
#include "string.h"
#include "xblast/modchip/xblastDebug.h"
#include <stdbool.h>

#define PCI_VENDOR_ID     0x00
#define PCI_LATENCY_TIMER 0x0d
#define NFORCE_ETHERNET   0x01C310DE // Device ID, vendor ID

#define MAC_LENGTH      6
#define HEADER_LENGTH   14 // Destination, source and type
#define MIN_FRAME_SIZE  60
#define MAX_FRAME_SIZE  1514 // Without the checksum at the end
#define NIC_BUFFER_SIZE 1564 // With some margin

// How many packets can wait. The card and the driver use the buffers one after the other, and then start over.
#define RX_RING 16
#define TX_RING 8

#define LINK_CHECK_TICKS (500 * TIMER_TICKS_PER_MS)

// In microseconds
#define STOP_POLL_DELAY   10
#define STOP_TIMEOUT      500000
#define STOP_DELAY        100
#define SETUP5_POLL_DELAY 5
#define SETUP5_TIMEOUT    50000
#define PHY_POLL_DELAY    10
#define PHY_TIMEOUT       10000

#define PHY_COUNT 32 // Addresses that a PHY can have

static volatile RingDescriptor txRing[TX_RING] __attribute__((aligned(32)));
static volatile RingDescriptor rxRing[RX_RING] __attribute__((aligned(32)));
static uint8_t                 txBuffers[TX_RING][NIC_BUFFER_SIZE] __attribute__((aligned(32)));
static uint8_t                 rxBuffers[RX_RING][NIC_BUFFER_SIZE] __attribute__((aligned(32)));
static uint32_t                nextTx, nextRx; // Descriptors that the driver uses next

static uint32_t                linkSpeed; // NVREG_LINKSPEED_...
static bool                    isFullDuplex;
static uint32_t                lastLinkCheck;
static int                     phyAddress;
static uint32_t                phyManufacturer;

static uint32_t                originalMac[2]; // As it was in the registers
char                           forcedeth_hw_addr[MAC_LENGTH];

static bool                    isFound, isRunning;

// Makes sure that the card got everything that was written before
static void                    flushWrites(void) {
    nicRead(0);
}

// Everything written before is in the RAM after this
static void memoryBarrier(void) {
    __asm__ __volatile__("lock; addl $0,0(%%esp)" : : : "memory");
}

// Waits until the bits of the mask have that value. Returns false if it takes too long. The times are in microseconds.
static bool waitForRegister(const uint32_t offset, const uint32_t mask, const uint32_t value, const int pollDelay, const int timeout) {
    flushWrites();
    for (int time = pollDelay; time <= timeout; time += pollDelay) {
        wait_us_blocking(pollDelay);
        if ((nicRead(offset) & mask) == value) {
            return true;
        }
    }
    return false;
}

// The PHY

static bool runPhyTransfer(const uint32_t control) {
    nicWrite(NvRegMIIControl, control);
    return waitForRegister(NvRegMIIControl, NVREG_MIICTL_INUSE, 0, PHY_POLL_DELAY, PHY_TIMEOUT);
}

static void preparePhyTransfer(void) {
    nicWrite(NvRegMIIStatus, NVREG_MIISTAT_MASK);
    if (nicRead(NvRegMIIControl) & NVREG_MIICTL_INUSE) {
        nicWrite(NvRegMIIControl, NVREG_MIICTL_INUSE);
        wait_us_blocking(50);
    }
}

// Returns the 16 bits value, or -1 if it can't be read
static int readPhyAt(const int address, const int phyRegister) {
    preparePhyTransfer();
    if (runPhyTransfer((address << NVREG_MIICTL_ADDRSHIFT) | phyRegister) == false || (nicRead(NvRegMIIStatus) & NVREG_MIISTAT_ERROR)) {
        debugSPIPrint(DEBUG_ETHERNET, "Can't read register %d of PHY %d\n", phyRegister, address);
        return -1;
    }
    return nicRead(NvRegMIIData);
}

static int readPhy(const int phyRegister) {
    return readPhyAt(phyAddress, phyRegister);
}

static bool writePhy(const int phyRegister, const int value) {
    preparePhyTransfer();
    nicWrite(NvRegMIIData, value);
    if (runPhyTransfer((phyAddress << NVREG_MIICTL_ADDRSHIFT) | phyRegister | NVREG_MIICTL_WRITE) == false) {
        debugSPIPrint(DEBUG_ETHERNET, "Can't write register %d of PHY %d\n", phyRegister, phyAddress);
        return false;
    }
    return true;
}

static bool changePhyBits(const int phyRegister, const int clear, const int set) {
    const int value = readPhy(phyRegister);

    return value >= 0 && writePhy(phyRegister, (value & ~clear) | set);
}

static bool setPhyBits(const int phyRegister, const int bits) {
    return changePhyBits(phyRegister, 0, bits);
}

static bool findPhy(void) {
    for (int i = 1; i < PHY_COUNT; i++) {
        const int id1 = readPhyAt(i, MII_PHYSID1);
        if (id1 < 0 || id1 == 0xffff) {
            continue;
        }
        const int id2 = readPhyAt(i, MII_PHYSID2);
        if (id2 < 0 || id2 == 0xffff) {
            continue;
        }

        phyAddress      = i;
        phyManufacturer = ((id1 & PHYID1_OUI_MASK) << PHYID1_OUI_SHFT) | ((id2 & PHYID2_OUI_MASK) >> PHYID2_OUI_SHFT);
        debugSPIPrint(DEBUG_ETHERNET, "PHY of manufacturer %X at address %d\n", phyManufacturer, i);
        return true;
    }
    debugSPIPrint(DEBUG_ETHERNET, "No PHY found\n");
    return false;
}

static bool resetPhy(void) {
    if (setPhyBits(MII_BMCR, BMCR_RESET) == false) {
        return false;
    }

    wait_us_blocking(500000);
    for (int i = 0; i < 101; i++) {
        wait_us_blocking(10000);
        if ((readPhy(MII_BMCR) & BMCR_RESET) == 0) {
            return true;
        }
    }
    return false;
}

static bool setupCicadaPhy(const uint32_t phyInterface) {
    if (phyInterface & PHY_RGMII) {
        if (changePhyBits(MII_RESV1, PHY_CICADA_RESV1_CLEAR, PHY_CICADA_RESV1_SET) == false || setPhyBits(MII_NCONFIG, PHY_CICADA_NCONFIG_SET) == false) {
            return false;
        }
    }
    return setPhyBits(MII_SREVISION, PHY_CICADA_SREVISION_SET);
}

// Starts looking for a link
static bool setupPhy(void) {
    uint32_t phyInterface;

    if (setPhyBits(MII_ADVERTISE, LPA_10HALF | LPA_10FULL | LPA_100HALF | LPA_100FULL | LPA_PAUSE_CAP | LPA_PAUSE_ASYM) == false) {
        return false;
    }
    phyInterface = nicRead(NvRegPhyInterface);
    if (resetPhy() == false) {
        return false;
    }
    if (phyManufacturer == PHY_OUI_CICADA && setupCicadaPhy(phyInterface) == false) {
        return false;
    }
    return setPhyBits(MII_BMCR, BMCR_ANRESTART | BMCR_ANENABLE);
}

// Starting and stopping

static void startReceiver(void) {
    if (nicRead(NvRegReceiverControl) & NVREG_RCVCTL_START) { // Already running? Stop it.
        nicWrite(NvRegReceiverControl, 0);
        flushWrites();
    }
    nicWrite(NvRegLinkSpeed, linkSpeed);
    flushWrites();
    nicWrite(NvRegReceiverControl, NVREG_RCVCTL_START);
    flushWrites();
}

static void stopReceiver(void) {
    nicWrite(NvRegReceiverControl, 0);
    if (waitForRegister(NvRegReceiverStatus, NVREG_RCVSTAT_BUSY, 0, STOP_POLL_DELAY, STOP_TIMEOUT) == false) {
        printk("stop_rx: ReceiverStatus remained busy");
    }
    wait_us_blocking(STOP_DELAY);
    nicWrite(NvRegLinkSpeed, 0);
}

static void startTransmitter(void) {
    nicWrite(NvRegTransmitterControl, NVREG_XMITCTL_START);
    flushWrites();
}

static void stopTransmitter(void) {
    nicWrite(NvRegTransmitterControl, 0);
    if (waitForRegister(NvRegTransmitterStatus, NVREG_XMITSTAT_BUSY, 0, STOP_POLL_DELAY, STOP_TIMEOUT) == false) {
        printk("stop_tx: TransmitterStatus remained busy");
    }
    wait_us_blocking(STOP_DELAY);
    nicWrite(NvRegTransmitPoll, 0);
}

// The card starts again with the first descriptors after this
static void resetRings(void) {
    nicWrite(NvRegTxRxControl, NVREG_TXRXCTL_BIT2 | NVREG_TXRXCTL_RESET);
    flushWrites();
    wait_us_blocking(4);
    nicWrite(NvRegTxRxControl, NVREG_TXRXCTL_BIT2);
    flushWrites();
}

// The card can write a packet to that buffer from now on
static void giveRxBuffer(const int index) {
    rxRing[index].PacketBuffer = (uint32_t)rxBuffers[index];
    rxRing[index].Length       = NIC_BUFFER_SIZE;
    memoryBarrier();
    rxRing[index].Flags = NV_RX_AVAIL;
}

static void initRings(void) {
    nextTx = 0;
    for (int i = 0; i < TX_RING; i++) {
        txRing[i].Flags = 0;
    }

    nextRx = 0;
    for (int i = 0; i < RX_RING; i++) {
        rxRing[i].Flags = 0;
        giveRxBuffer(i);
    }
}

// The link

static void setDuplexMode(void) {
    nicWrite(NvRegMisc1, NVREG_MISC1_FORCE | (isFullDuplex ? 0 : NVREG_MISC1_HD));
}

static void applyLinkSettings(void) {
    uint32_t phyInterface = nicRead(NvRegPhyInterface) & ~(PHY_HALF | PHY_100 | PHY_1000);

    if (isFullDuplex == false) {
        phyInterface |= PHY_HALF;
    }
    if (linkSpeed == (NVREG_LINKSPEED_FORCE | NVREG_LINKSPEED_100)) {
        phyInterface |= PHY_100;
    }
    nicWrite(NvRegPhyInterface, phyInterface);
    setDuplexMode();
    flushWrites();
}

// Uses the best mode that both ends of the cable can do. Returns false if there's no link, or if it's still negotiating:
// checkLink() tries again later.
static bool updateLink(void) {
    int      status, modes;
    uint32_t newSpeed;
    bool     newDuplex;

    readPhy(MII_BMSR); // Remembers that the link was lost until it's read, we want the current value
    status = readPhy(MII_BMSR);
    if (status < 0 || (status & BMSR_LSTATUS) == 0 || (status & BMSR_ANEGCOMPLETE) == 0) {
        return false;
    }

    modes = readPhy(MII_ADVERTISE);
    modes &= readPhy(MII_LPA);
    if (modes & (LPA_100FULL | LPA_100HALF)) {
        newSpeed  = NVREG_LINKSPEED_FORCE | NVREG_LINKSPEED_100;
        newDuplex = modes & LPA_100FULL;
    } else {
        newSpeed  = NVREG_LINKSPEED_FORCE | NVREG_LINKSPEED_10;
        newDuplex = modes & LPA_10FULL;
    }

    if (isFullDuplex != newDuplex || linkSpeed != newSpeed) {
        debugSPIPrint(DEBUG_ETHERNET, "New link: %s, %s duplex\n", (modes & (LPA_100FULL | LPA_100HALF)) ? "100 Mbps" : "10 Mbps", newDuplex ? "full" : "half");
        stopReceiver();
        isFullDuplex = newDuplex;
        linkSpeed    = newSpeed;
        applyLinkSettings();
        startReceiver();
    }
    return true;
}

// Interrupts are not used, so this has to be called regularly. The link can take more than
// 3 seconds to come up, and the cable can be moved to another switch.
static void checkLink(void) {
    const uint32_t now = IoInputDword(TIMER_PORT);

    if (now - lastLinkCheck >= LINK_CHECK_TICKS) {
        lastLinkCheck = now;
        updateLink();
    }
}

// Up to 3 seconds
static void waitForLink(void) {
    for (int i = 0; i < 30; i++) {
        if (updateLink()) {
            return;
        }
        wait_us_blocking(100000);
    }
    printk("no link yet, is the cable connected?\n");
}

// Setup of the card. The order of the registers comes from the Linux driver, better not to change it.

static void setPacketFilter(const uint32_t flags) {
    nicWrite(NvRegMulticastAddrA, NVREG_MCASTADDRA_FORCE);
    nicWrite(NvRegMulticastAddrB, 0);
    nicWrite(NvRegMulticastMaskA, 0);
    nicWrite(NvRegMulticastMaskB, 0);
    nicWrite(NvRegPacketFilterFlags, flags);
}

static void stopEverything(void) {
    setPacketFilter(0);
    nicWrite(NvRegTransmitterControl, 0);
    nicWrite(NvRegReceiverControl, 0);
    nicWrite(NvRegAdapterControl, 0);
}

static void setMacAddress(void) {
    const uint8_t* mac = (const uint8_t*)forcedeth_hw_addr;

    nicWrite(NvRegMacAddrA, mac[0] | (mac[1] << 8) | (mac[2] << 16) | ((uint32_t)mac[3] << 24));
    nicWrite(NvRegMacAddrB, mac[4] | (mac[5] << 8));
}

static void setupRings(void) {
    nicWrite(NvRegRxRingPhysAddr, (uint32_t)rxRing);
    nicWrite(NvRegTxRingPhysAddr, (uint32_t)txRing);
    nicWrite(NvRegRingSizes, ((RX_RING - 1) << NVREG_RINGSZ_RXSHIFT) | ((TX_RING - 1) << NVREG_RINGSZ_TXSHIFT));
}

static void setupTransfers(void) {
    linkSpeed    = NVREG_LINKSPEED_FORCE | NVREG_LINKSPEED_10; // Until updateLink() knows better
    isFullDuplex = false;
    nicWrite(NvRegLinkSpeed, linkSpeed);
    nicWrite(NvRegTxWatermark, NVREG_TX_WM_DESC1_DEFAULT);
    nicWrite(NvRegTxRxControl, 0);
    flushWrites();
    nicWrite(NvRegTxRxControl, NVREG_TXRXCTL_BIT1);
    if (waitForRegister(NvRegUnknownSetupReg5, NVREG_UNKSETUP5_BIT31, NVREG_UNKSETUP5_BIT31, SETUP5_POLL_DELAY, SETUP5_TIMEOUT) == false) {
        debugSPIPrint(DEBUG_ETHERNET, "SetupReg5 bit 31 remained off\n");
    }
    nicWrite(NvRegMIIMask, 0);
    nicWrite(NvRegMIIStatus, NVREG_MIISTAT_MASK);

    setDuplexMode();
    nicWrite(NvRegTransmitterStatus, nicRead(NvRegTransmitterStatus));
    nicWrite(NvRegPacketFilterFlags, NVREG_PFF_ALWAYS);
    nicWrite(NvRegOffloadConfig, NIC_BUFFER_SIZE);
    nicWrite(NvRegReceiverStatus, nicRead(NvRegReceiverStatus));
}

static void setupAdapter(void) {
    nicWrite(NvRegSlotTime, NVREG_SLOTTIME_10_100_FULL | (0xC9 & NVREG_SLOTTIME_MASK)); // Linux uses a random number
    nicWrite(NvRegTxDeferral, NVREG_TX_DEFERRAL_RGMII_10_100);
    nicWrite(NvRegRxDeferral, NVREG_RX_DEFERRAL_DEFAULT);
    nicWrite(NvRegPollingInterval, NVREG_POLL_DEFAULT);
    nicWrite(NvRegUnknownSetupReg6, NVREG_UNKSETUP6_VAL);
    nicWrite(NvRegAdapterControl, (phyAddress << NVREG_ADAPTCTL_PHYSHIFT) | NVREG_ADAPTCTL_PHYVALID | NVREG_ADAPTCTL_RUNNING);
    nicWrite(NvRegMIISpeed, NVREG_MIISPEED_BIT8 | NVREG_MIIDELAY);
    nicWrite(NvRegMIIMask, NVREG_MII_LINKCHANGE);
    nicWrite(NvRegWakeUpFlags, NVREG_WAKEUPFLAGS_VAL);
}

static void powerUp(void) {
    const uint32_t state = nicRead(NvRegPowerState);

    if ((state & NVREG_POWERSTATE_POWEREDUP) == 0) {
        nicWrite(NvRegPowerState, state | NVREG_POWERSTATE_POWEREDUP);
    }
    flushWrites();
    wait_us_blocking(10);
    nicWrite(NvRegPowerState, nicRead(NvRegPowerState) | NVREG_POWERSTATE_VALID);
}

static void disableInterrupts(void) {
    nicWrite(NvRegIrqMask, 0);
    flushWrites();
}

static void setupCard(void) {
    stopEverything();
    initRings();
    nicWrite(NvRegLinkSpeed, 0);
    nicWrite(NvRegTransmitPoll, 0);
    resetRings();
    nicWrite(NvRegUnknownSetupReg6, 0);

    setMacAddress();
    setupRings();
    setupTransfers();
    setupAdapter();
    powerUp();

    disableInterrupts();
    nicWrite(NvRegMIIStatus, NVREG_MIISTAT_MASK);
    nicWrite(NvRegIrqStatus, NVREG_IRQSTAT_MASK);
    flushWrites();
    setPacketFilter(NVREG_PFF_ALWAYS | NVREG_PFF_MYADDR);

    // Again, with the receiver stopped
    stopReceiver();
    setPacketFilter(NVREG_PFF_ALWAYS | NVREG_PFF_MYADDR);
    startReceiver();

    nicRead(NvRegMIIStatus);
    nicWrite(NvRegMIIStatus, NVREG_MIISTAT_MASK);
    waitForLink();
    startTransmitter();
}

// Always at the same place. BootPciPeripheralInitialization() enables it and sets its address.
static bool findCard(void) {
    if (PciReadDword(BUS_0, DEV_4, FUNC_0, PCI_VENDOR_ID) != NFORCE_ETHERNET) {
        return false;
    }
    if (PciReadByte(BUS_0, DEV_4, FUNC_0, PCI_LATENCY_TIMER) < 32) {
        PciWriteByte(BUS_0, DEV_4, FUNC_0, PCI_LATENCY_TIMER, 32);
    }
    return true;
}

// Backwards in the registers, BootResetAction() writes it that way. Returns false if it can't be right.
static bool readMacAddress(void) {
    static const char zeros[MAC_LENGTH] = {0};

    originalMac[0]                      = nicRead(NvRegMacAddrA);
    originalMac[1]                      = nicRead(NvRegMacAddrB);

    forcedeth_hw_addr[0]                = originalMac[1] >> 8;
    forcedeth_hw_addr[1]                = originalMac[1];
    forcedeth_hw_addr[2]                = originalMac[0] >> 24;
    forcedeth_hw_addr[3]                = originalMac[0] >> 16;
    forcedeth_hw_addr[4]                = originalMac[0] >> 8;
    forcedeth_hw_addr[5]                = originalMac[0];

    // The first bit is for addresses that several cards listen to
    return (forcedeth_hw_addr[0] & 1) == 0 && memcmp(forcedeth_hw_addr, zeros, MAC_LENGTH) != 0;
}

// Only done once, it takes long. Returns false if there's no card that can be used.
static bool initCard(void) {
    if (findCard() == false) {
        return false;
    }
    if (readMacAddress() == false) {
        const uint8_t* mac = (const uint8_t*)forcedeth_hw_addr;

        printk("Invalid MAC address: %02X:%02X:%02X:%02X:%02X:%02X\n", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
        return false;
    }
    if (findPhy() && setupPhy() == false) {
        debugSPIPrint(DEBUG_ETHERNET, "PHY setup failed\n");
    }
    return true;
}

int eth_start(void) {
    if (isRunning) {
        return 1;
    }
    if (isFound == false) {
        isFound = initCard();
    }
    if (isFound == false) {
        return 0;
    }
    setupCard();
    isRunning = true;
    return 1;
}

static bool isSending(void) {
    for (int i = 0; i < TX_RING; i++) {
        if (txRing[i].Flags & NV_TX_VALID) {
            return true;
        }
    }
    return false;
}

void eth_stop(void) {
    if (isRunning == false) {
        return;
    }
    isRunning = false;

    // The last packets may still be waiting. Without a link they never leave.
    for (int i = 0; i < 1000 && isSending(); i++) {
        wait_us_blocking(10);
    }
    stopTransmitter();
    stopReceiver();
    disableInterrupts();

    // Whoever uses the card next expects it like this
    nicWrite(NvRegMacAddrA, originalMac[0]);
    nicWrite(NvRegMacAddrB, originalMac[1]);
}

static bool isUsable(const uint16_t flags) {
    if ((flags & NV_RX_DESCRIPTORVALID) == 0) {
        return false;
    }
    return (flags & NV_RX_ERROR) == 0 || (flags & NV_RX_DROP_MASK) == 0;
}

int eth_poll_into(char* buffer, int* length) {
    if (isRunning == false) {
        return 0;
    }
    checkLink();

    for (int i = 0; i < RX_RING; i++) {
        const int      index = nextRx % RX_RING;
        const uint16_t flags = rxRing[index].Flags;

        if (flags & NV_RX_AVAIL) { // The card didn't use it yet
            return 0;
        }

        nextRx++;
        if (isUsable(flags)) {
            *length = rxRing[index].Length;
            if (*length > MAX_FRAME_SIZE) {
                *length = MAX_FRAME_SIZE;
            }
            memcpy(buffer, rxBuffers[index], *length);
        }
        giveRxBuffer(index); // Only this one, the next ones may already have other packets
        if (isUsable(flags)) {
            return 1;
        }
    }
    return 0;
}

void eth_transmit(const char* destination, uint32_t type, uint32_t size, const void* data) {
    const int index  = nextTx % TX_RING;
    uint8_t*  buffer = txBuffers[index];

    if (isRunning == false) {
        return;
    }

    // All of them are waiting? Give the card some time to send the oldest one.
    for (int i = 0; i < 200 && (txRing[index].Flags & NV_TX_VALID); i++) {
        wait_us_blocking(10);
    }

    memcpy(buffer, destination, MAC_LENGTH);
    memcpy(&buffer[MAC_LENGTH], forcedeth_hw_addr, MAC_LENGTH);
    buffer[2 * MAC_LENGTH]     = type >> 8;
    buffer[2 * MAC_LENGTH + 1] = type;
    memcpy(&buffer[HEADER_LENGTH], data, size);

    size += HEADER_LENGTH;
    while (size < MIN_FRAME_SIZE) {
        buffer[size++] = 0;
    }

    txRing[index].PacketBuffer = (uint32_t)buffer;
    txRing[index].Length       = size - 1; // That's how the card wants it
    memoryBarrier();
    txRing[index].Flags = NV_TX_LASTPACKET | NV_TX_LASTPACKET1 | NV_TX_VALID;

    nicWrite(NvRegTxRxControl, NVREG_TXRXCTL_KICK);
    flushWrites();
    flushWrites(); // Duplicated to force a delay necessary for the hardware
    nextTx++;
}
