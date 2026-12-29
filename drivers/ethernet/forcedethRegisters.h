// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef DRIVERS_ETHERNET_FORCEDETHREGISTERS_H_
#define DRIVERS_ETHERNET_FORCEDETHREGISTERS_H_

#include <stdint.h>

// The registers of the network card. The names are the ones of the Linux driver, forcedeth.c
// It was written without documentation from NVIDIA, that's why some of them are unknown.

// Set by BootPciPeripheralInitialization()
#define NIC_BASE 0xFEF00000

static inline uint32_t nicRead(const uint32_t offset) {
    return *(volatile uint32_t*)(NIC_BASE + offset);
}

static inline void nicWrite(const uint32_t offset, const uint32_t value) {
    *(volatile uint32_t*)(NIC_BASE + offset) = value;
}

enum {
    NvRegIrqStatus          = 0x000,
    NvRegIrqMask            = 0x004,
    NvRegUnknownSetupReg6   = 0x008,
    NvRegPollingInterval    = 0x00C,
    NvRegMisc1              = 0x080,
    NvRegTransmitterControl = 0x084,
    NvRegTransmitterStatus  = 0x088,
    NvRegPacketFilterFlags  = 0x08C,
    NvRegOffloadConfig      = 0x090,
    NvRegReceiverControl    = 0x094,
    NvRegReceiverStatus     = 0x098,
    NvRegSlotTime           = 0x09C,
    NvRegTxDeferral         = 0x0A0,
    NvRegRxDeferral         = 0x0A4,
    NvRegMacAddrA           = 0x0A8,
    NvRegMacAddrB           = 0x0AC,
    NvRegMulticastAddrA     = 0x0B0,
    NvRegMulticastAddrB     = 0x0B4,
    NvRegMulticastMaskA     = 0x0B8,
    NvRegMulticastMaskB     = 0x0BC,
    NvRegPhyInterface       = 0x0C0,
    NvRegTxRingPhysAddr     = 0x100,
    NvRegRxRingPhysAddr     = 0x104,
    NvRegRingSizes          = 0x108,
    NvRegTransmitPoll       = 0x10C,
    NvRegLinkSpeed          = 0x110,
    NvRegUnknownSetupReg5   = 0x130,
    NvRegTxWatermark        = 0x13C,
    NvRegTxRxControl        = 0x144,
    NvRegMIIStatus          = 0x180,
    NvRegMIIMask            = 0x184,
    NvRegAdapterControl     = 0x188,
    NvRegMIISpeed           = 0x18C,
    NvRegMIIControl         = 0x190,
    NvRegMIIData            = 0x194,
    NvRegWakeUpFlags        = 0x200,
    NvRegPowerState         = 0x26C,
};

// NvRegIrqStatus
#define NVREG_IRQSTAT_MASK 0x1ff

// NvRegUnknownSetupReg6
#define NVREG_UNKSETUP6_VAL 3

// NvRegPollingInterval: of the timer of the card, 97 is 1 ms
#define NVREG_POLL_DEFAULT 970

// NvRegMisc1
#define NVREG_MISC1_HD    0x02 // Half duplex
#define NVREG_MISC1_FORCE 0x3b0f3c

// NvRegTransmitterControl and NvRegTransmitterStatus
#define NVREG_XMITCTL_START 0x01
#define NVREG_XMITSTAT_BUSY 0x01

// NvRegPacketFilterFlags
#define NVREG_PFF_ALWAYS 0x7F0008
#define NVREG_PFF_MYADDR 0x20 // Only the packets for this MAC address, and broadcasts

// NvRegReceiverControl and NvRegReceiverStatus
#define NVREG_RCVCTL_START 0x01
#define NVREG_RCVSTAT_BUSY 0x01

// NvRegSlotTime
#define NVREG_SLOTTIME_10_100_FULL 0x7f00
#define NVREG_SLOTTIME_MASK        0x00ff // A number that should be different for each card

// NvRegTxDeferral and NvRegRxDeferral
#define NVREG_TX_DEFERRAL_RGMII_10_100 0x16070f
#define NVREG_RX_DEFERRAL_DEFAULT      0x16

// NvRegMulticastAddrA
#define NVREG_MCASTADDRA_FORCE 0x01

// NvRegPhyInterface
#define PHY_RGMII 0x10000000
#define PHY_HALF  0x100
#define PHY_1000  0x2
#define PHY_100   0x1

// NvRegRingSizes
#define NVREG_RINGSZ_TXSHIFT 0
#define NVREG_RINGSZ_RXSHIFT 16

// NvRegLinkSpeed
#define NVREG_LINKSPEED_FORCE 0x10000
#define NVREG_LINKSPEED_10    1000
#define NVREG_LINKSPEED_100   100

// NvRegUnknownSetupReg5
#define NVREG_UNKSETUP5_BIT31 0x80000000

// NvRegTxWatermark
#define NVREG_TX_WM_DESC1_DEFAULT 0x200010

// NvRegTxRxControl
#define NVREG_TXRXCTL_KICK  0x0001 // There's something to send
#define NVREG_TXRXCTL_BIT1  0x0002
#define NVREG_TXRXCTL_BIT2  0x0004
#define NVREG_TXRXCTL_RESET 0x0010

// NvRegMIIStatus: writing the bits back clears them
#define NVREG_MIISTAT_ERROR 0x0001
#define NVREG_MIISTAT_MASK  0x000f

// NvRegMIIMask
#define NVREG_MII_LINKCHANGE 0x0008

// NvRegAdapterControl
#define NVREG_ADAPTCTL_PHYVALID 0x40000
#define NVREG_ADAPTCTL_RUNNING  0x100000
#define NVREG_ADAPTCTL_PHYSHIFT 24

// NvRegMIISpeed
#define NVREG_MIISPEED_BIT8 0x100
#define NVREG_MIIDELAY      5

// NvRegMIIControl
#define NVREG_MIICTL_INUSE     0x08000
#define NVREG_MIICTL_WRITE     0x00400
#define NVREG_MIICTL_ADDRSHIFT 5

// NvRegWakeUpFlags
#define NVREG_WAKEUPFLAGS_VAL 0x7770

// NvRegPowerState
#define NVREG_POWERSTATE_POWEREDUP 0x8000
#define NVREG_POWERSTATE_VALID     0x0100

// The card reads and writes the packets in the RAM. One of these describes each buffer.
typedef struct {
    uint32_t PacketBuffer; // Its address
    uint16_t Length;
    uint16_t Flags;
} RingDescriptor;

// Flags of a packet to send. The card clears NV_TX_VALID once it's done with it.
#define NV_TX_LASTPACKET  (1 << 0)
#define NV_TX_LASTPACKET1 (1 << 8)
#define NV_TX_VALID       (1 << 15)

// Flags of a buffer for received packets. The card clears NV_RX_AVAIL once there's a packet in it.
#define NV_RX_DESCRIPTORVALID (1 << 0)
#define NV_RX_ERROR1          (1 << 7)
#define NV_RX_ERROR2          (1 << 8)
#define NV_RX_ERROR3          (1 << 9)
#define NV_RX_CRCERR          (1 << 11)
#define NV_RX_OVERFLOW        (1 << 12)
#define NV_RX_ERROR           (1 << 14)
#define NV_RX_AVAIL           (1 << 15)
// The packet can't be used. Other errors don't matter: ERROR4 (length mismatch) and FRAMINGERR.
#define NV_RX_DROP_MASK (NV_RX_ERROR1 | NV_RX_ERROR2 | NV_RX_ERROR3 | NV_RX_CRCERR | NV_RX_OVERFLOW)

// The PHY is the chip that drives the cable. It has standard registers, read and written through NvRegMIIControl.
#define MII_BMCR      0x00 // Basic mode control
#define MII_BMSR      0x01 // Basic mode status
#define MII_PHYSID1   0x02
#define MII_PHYSID2   0x03
#define MII_ADVERTISE 0x04 // What we can do
#define MII_LPA       0x05 // What the other end of the cable can do
#define MII_SREVISION 0x16
#define MII_RESV1     0x17
#define MII_NCONFIG   0x1c

// MII_BMCR
#define BMCR_ANRESTART 0x0200 // Auto negotiation
#define BMCR_ANENABLE  0x1000
#define BMCR_RESET     0x8000

// MII_BMSR
#define BMSR_LSTATUS      0x0004 // There's a link
#define BMSR_ANEGCOMPLETE 0x0020

// MII_ADVERTISE and MII_LPA
#define LPA_10HALF     0x0020
#define LPA_10FULL     0x0040
#define LPA_100HALF    0x0080
#define LPA_100FULL    0x0100
#define LPA_PAUSE_CAP  0x0400
#define LPA_PAUSE_ASYM 0x0800

// MII_PHYSID1 and MII_PHYSID2 have the number of the manufacturer
#define PHYID1_OUI_MASK 0x03ff
#define PHYID1_OUI_SHFT 6
#define PHYID2_OUI_MASK 0xfc00
#define PHYID2_OUI_SHFT 10
#define PHY_OUI_CICADA  0x03f1

// Special setup for the ones of Cicada
#define PHY_CICADA_RESV1_CLEAR   0xfe00 // Bits of MII_RESV1
#define PHY_CICADA_RESV1_SET     0x1200
#define PHY_CICADA_NCONFIG_SET   0x0004
#define PHY_CICADA_SREVISION_SET 0x2000

#endif /* DRIVERS_ETHERNET_FORCEDETHREGISTERS_H_ */
