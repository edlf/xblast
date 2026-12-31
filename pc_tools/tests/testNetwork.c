// SPDX-License-Identifier: GPL-2.0-or-later

#include "drivers/ethernet/forcedethRegisters.h"
#include "ioports.h"
#include "lib/time/timeManagement.h"
#include "pci.h"
#include "string.h"
#include "tests.h"
#include <stdbool.h>

static uint32_t readRegister(uint32_t offset);
static void     writeRegister(uint32_t offset, uint32_t value);
static void     fakeDelay(uint32_t us);
static uint32_t fakeTicks(uint16_t port);
static uint32_t fakeCardId(void);

// The driver, that talks to the card below
#define nicRead                        readRegister
#define nicWrite                       writeRegister
#define wait_us_blocking               fakeDelay
#define IoInputDword                   fakeTicks
#define PciReadDword(bus, device, reg) fakeCardId()
#define PciReadByte(bus, device, reg)  32
#define PciWriteByte(bus, device, reg, value)
#include "drivers/ethernet/forcedeth.c"

#define LINK_UP       (BMSR_LSTATUS | BMSR_ANEGCOMPLETE)
#define FRAME_SIZE    100
#define SEND_DELAY_US 50 // For each packet

static const uint8_t mac[6] = {0x00, 0x50, 0xF2, 0x12, 0x34, 0x57}; // Would be refused if it was read backwards

static struct {
    uint32_t registers[0x400 / 4];
    bool     exists;
    bool     hasLink;
    int      linkModes;   // LPA_..., what the other end can do
    bool     isPhyBroken; // Can be found, but nothing else can be read
    int      phyWrites;
    uint32_t time; // In microseconds
    uint32_t sendTime;
    int      probeCount;
    int      rxIndex, txIndex;
    int      sentCount;
    char     lastSent[FRAME_SIZE];
} card;

#define REGISTER(offset) card.registers[(offset) / 4]

static void sendPackets(void) {
    volatile RingDescriptor* ring = (volatile RingDescriptor*)REGISTER(NvRegTxRingPhysAddr);

    while (ring != NULL && card.hasLink && (REGISTER(NvRegTransmitterControl) & NVREG_XMITCTL_START) &&
           (ring[card.txIndex].Flags & NV_TX_VALID) && card.time - card.sendTime >= SEND_DELAY_US) {
        memcpy(card.lastSent, (void*)ring[card.txIndex].PacketBuffer, FRAME_SIZE);
        ring[card.txIndex].Flags &= ~NV_TX_VALID;
        card.txIndex = (card.txIndex + 1) % TX_RING;
        card.sendTime += SEND_DELAY_US;
        card.sentCount++;
    }
}

// Returns false if the card didn't write it to the RAM
static bool receivePacket(uint8_t content) {
    volatile RingDescriptor* ring = (volatile RingDescriptor*)REGISTER(NvRegRxRingPhysAddr);

    if (ring == NULL || (REGISTER(NvRegReceiverControl) & NVREG_RCVCTL_START) == 0 || (ring[card.rxIndex].Flags & NV_RX_AVAIL) == 0) {
        return false;
    }
    memset((void*)ring[card.rxIndex].PacketBuffer, content, FRAME_SIZE);
    ring[card.rxIndex].Length = FRAME_SIZE;
    ring[card.rxIndex].Flags  = NV_RX_DESCRIPTORVALID;
    card.rxIndex              = (card.rxIndex + 1) % RX_RING;
    return true;
}

static uint32_t readRegister(uint32_t offset) {
    return REGISTER(offset);
}

static void writeRegister(uint32_t offset, uint32_t value) {
    switch (offset) {
    case NvRegTxRxControl:
        if (value & NVREG_TXRXCTL_RESET) {
            card.rxIndex = 0;
            card.txIndex = 0;
        }
        if (value & NVREG_TXRXCTL_KICK) {
            card.sendTime = card.time;
        }
        break;
    case NvRegTxWatermark:
        REGISTER(NvRegUnknownSetupReg5) = NVREG_UNKSETUP5_BIT31;
        break;
    case NvRegMIIStatus: // Clears it
        value = 0;
        break;
    case NvRegMIIControl:
        value &= ~NVREG_MIICTL_INUSE;
        if (value & NVREG_MIICTL_WRITE) {
            card.phyWrites++;
        } else {
            if (card.isPhyBroken && (value & 0x1F) != MII_PHYSID1 && (value & 0x1F) != MII_PHYSID2) {
                REGISTER(NvRegMIIStatus) = NVREG_MIISTAT_ERROR;
            }
            switch (value & 0x1F) {
            case MII_BMSR:
                REGISTER(NvRegMIIData) = card.hasLink ? LINK_UP : 0;
                break;
            case MII_ADVERTISE:
                REGISTER(NvRegMIIData) = LPA_100FULL | LPA_100HALF | LPA_10FULL | LPA_10HALF;
                break;
            case MII_LPA:
                REGISTER(NvRegMIIData) = card.linkModes;
                break;
            default:
                REGISTER(NvRegMIIData) = 0;
                break;
            }
        }
        break;
    }
    REGISTER(offset) = value;
}

static void fakeDelay(uint32_t us) {
    card.time += us;
    sendPackets();
}

static uint32_t fakeTicks(uint16_t port) {
    CHECK(port == TIMER_PORT);
    return card.time / 100 * 358;
}

static uint32_t fakeCardId(void) {
    card.probeCount++;
    return card.exists ? NFORCE_ETHERNET : 0xFFFFFFFF;
}

// The MAC address is backwards in the registers, like BootResetAction() writes it. The driver corrects it.
static void setMac(void) {
    for (int i = 0; i < 6; i++) {
        ((uint8_t*)&REGISTER(NvRegMacAddrA))[i] = mac[5 - i];
    }
}

static bool isMacCorrect(void) {
    return memcmp(&REGISTER(NvRegMacAddrA), mac, 6) == 0;
}

static void start(void) {
    memset(&card, 0, sizeof(card));
    card.exists    = true;
    card.hasLink   = true;
    card.linkModes = LPA_100FULL;
    setMac();
    isFound        = false;
    isRunning      = false;
    isResettingPhy = false;
}

// Until it's over. The menus have to go on meanwhile.
static bool startCard(void) {
    EthernetStart result = EthernetStart_Busy;

    for (int i = 0; i < 10000 && result == EthernetStart_Busy; i++) {
        const uint32_t startTime = card.time;

        result                   = eth_start();
        CHECK(card.time - startTime < 5000);
        fakeDelay(1000);
    }
    return result == EthernetStart_Done;
}

static void sendPacket(char content) {
    char data[FRAME_SIZE];

    memset(data, content, sizeof(data));
    eth_transmit("\xFF\xFF\xFF\xFF\xFF\xFF", 0x800, sizeof(data), data);
}

static bool canReceive(uint8_t content) {
    char buffer[MAX_FRAME_SIZE];
    int  length = 0;

    return receivePacket(content) && eth_poll_into(buffer, &length) && length == FRAME_SIZE && (uint8_t)buffer[50] == content;
}

static void testSessions(void) {
    startTest("Network: started and stopped several times");
    start();
    for (int i = 0; i < 5; i++) {
        CHECK(startCard());
        CHECK(startCard()); // Already running
        CHECK(isMacCorrect() && memcmp(forcedeth_hw_addr, mac, 6) == 0);
        for (int n = 0; n < RX_RING * 2 + 3; n++) {
            CHECK(canReceive(i * 16 + n));
        }
        for (int n = 0; n < TX_RING + 3; n++) {
            sendPacket(n);
        }
        eth_stop();
        eth_stop();
        CHECK(card.sentCount == (i + 1) * (TX_RING + 3)); // Also the ones that were still waiting
        CHECK(card.lastSent[50] == TX_RING + 2 && memcmp(&card.lastSent[6], mac, 6) == 0);
    }
    CHECK(card.probeCount == 1); // It takes long
}

static void testStopped(void) {
    static uint8_t oldBuffers[sizeof(rxBuffers)];
    char           buffer[MAX_FRAME_SIZE];
    int            length;

    startTest("Network: a stopped card leaves the RAM alone");
    start();
    eth_stop(); // Never started
    CHECK(eth_poll_into(buffer, &length) == 0);

    CHECK(startCard());
    CHECK(receivePacket(1)); // Nobody reads this one
    eth_stop();
    memcpy(oldBuffers, rxBuffers, sizeof(rxBuffers));
    CHECK(receivePacket(2) == false);
    CHECK(memcmp(oldBuffers, rxBuffers, sizeof(rxBuffers)) == 0);
    CHECK(eth_poll_into(buffer, &length) == 0);

    sendPacket(3);
    fakeDelay(1000000);
    CHECK(card.sentCount == 0);

    setMac(); // "Restart XBlast OS" does it
    CHECK(startCard() && isMacCorrect());
    CHECK(canReceive(4));
}

static void testNoLink(void) {
    uint32_t startTime;

    startTest("Network: no cable or no card");
    start();
    card.hasLink = false;
    CHECK(startCard() && card.time < 1000000 && eth_has_link() == false);
    sendPacket(1);
    startTime = card.time;
    eth_stop();
    CHECK(card.time - startTime < 100000);
    CHECK((REGISTER(NvRegReceiverControl) | REGISTER(NvRegTransmitterControl)) == 0);

    card.hasLink = true;
    CHECK(startCard());
    sendPacket(2);
    fakeDelay(1000);
    CHECK(card.sentCount == 1 && card.lastSent[50] == 2); // Not the old one
    CHECK(eth_has_link());
    eth_stop();

    start();
    card.exists = false;
    CHECK(startCard() == false);
    eth_stop();
    card.exists = true;
    CHECK(startCard() && canReceive(5));
    eth_stop();
}

static bool isLinkSeen(void) {
    char buffer[MAX_FRAME_SIZE];
    int  length;

    fakeDelay(600000);
    eth_poll_into(buffer, &length);
    return eth_has_link();
}

static void testLateLink(void) {
    startTest("Network: the cable is connected later");
    start();
    card.hasLink = false;
    CHECK(startCard() && isLinkSeen() == false);
    card.hasLink = true;
    CHECK(isLinkSeen() && canReceive(1));
    CHECK(REGISTER(NvRegLinkSpeed) == (NVREG_LINKSPEED_FORCE | NVREG_LINKSPEED_100));
    sendPacket(2);
    fakeDelay(1000);
    CHECK(card.lastSent[50] == 2);
    card.hasLink = false;
    CHECK(isLinkSeen() == false);
    eth_stop();
    card.hasLink = true;
    CHECK(eth_has_link() == false);
}

static void testStoppedEarly(void) {
    startTest("Network: stopped before it was started completely");
    start();
    CHECK(eth_start() == EthernetStart_Busy);
    fakeDelay(100000);
    CHECK(eth_start() == EthernetStart_Busy);
    eth_stop();
    CHECK((REGISTER(NvRegReceiverControl) | REGISTER(NvRegTransmitterControl)) == 0);
    fakeDelay(1000000);
    CHECK(eth_start() == EthernetStart_Busy); // The reset starts over
    CHECK(startCard() && canReceive(1));
    eth_stop();

    start();
    memset(&REGISTER(NvRegMacAddrA), 0, 8);
    CHECK(eth_start() == EthernetStart_InvalidMac);
}

static void testLinkModes(void) {
    static const struct {
        int      modes;
        uint32_t speed;
        uint32_t phyInterface;
    } links[] = {
        {LPA_100FULL | LPA_100HALF | LPA_10FULL | LPA_10HALF, NVREG_LINKSPEED_100,            PHY_100},
        {                           LPA_100HALF | LPA_10FULL, NVREG_LINKSPEED_100, PHY_100 | PHY_HALF},
        {                            LPA_10FULL | LPA_10HALF,  NVREG_LINKSPEED_10,                  0},
        {                                         LPA_10HALF,  NVREG_LINKSPEED_10,           PHY_HALF},
    };
    char buffer[MAX_FRAME_SIZE];
    int  length;

    startTest("Network: speed of the link");
    start();
    for (int i = 0; i < 4; i++) {
        const bool isHalf = links[i].phyInterface & PHY_HALF;

        // The cable is moved to another switch
        card.linkModes    = links[i].modes;
        CHECK(startCard());
        fakeDelay(1000000);
        eth_poll_into(buffer, &length);
        CHECK(REGISTER(NvRegLinkSpeed) == (NVREG_LINKSPEED_FORCE | links[i].speed));
        CHECK(REGISTER(NvRegMisc1) == (NVREG_MISC1_FORCE | (isHalf ? NVREG_MISC1_HD : 0)));
        CHECK(REGISTER(NvRegPhyInterface) == links[i].phyInterface);
        CHECK(canReceive(i));
    }
    eth_stop();

    // Nothing is written to it after a failed read
    start();
    card.isPhyBroken = true;
    CHECK(startCard() && card.phyWrites == 0);
    eth_stop();
}

void testNetwork(void) {
    testLinkModes();
    testSessions();
    testStopped();
    testNoLink();
    testLateLink();
    testStoppedEarly();
}
