// SPDX-License-Identifier: GPL-2.0-or-later

#include "etherboot.h"
#include "nic.h"
#include "string.h"
#include "tests.h"
#include <stdbool.h>

static uint32_t readRegister(uint32_t address);
static void     writeRegister(uint32_t value, uint32_t address);
static void     fakeDelay(uint32_t us);
static uint32_t fakeTicks(void);
static int      fakeFindCard(void);

// The driver, that talks to the card below
#undef readl
#undef writel
#define readl(address)         readRegister((uint32_t)(address))
#define writel(value, address) writeRegister(value, (uint32_t)(address))
#define udelay                 fakeDelay
#define currticks              fakeTicks
#define find_card              fakeFindCard
const uint32_t virt_offset = 0;
#include "drivers/ethernet/forcedeth.c"
#include "drivers/ethernet/nic.c"

#define LINK_UP       (BMSR_LSTATUS | BMSR_ANEGCOMPLETE)
#define FRAME_SIZE    100
#define SEND_DELAY_US 50 // For each packet

static const uint8_t mac[6] = {0x00, 0x50, 0xF2, 0x12, 0x34, 0x57}; // Would be refused if it was read backwards

static struct {
    uint32_t registers[0x400 / 4];
    bool     exists;
    bool     hasLink;
    uint32_t time; // In microseconds
    uint32_t sendTime;
    int      probeCount;
    int      rxIndex, txIndex;
    int      sentCount;
    char     lastSent[FRAME_SIZE];
} card;

#define REGISTER(offset) card.registers[(offset) / 4]

static void sendPackets(void) {
    struct ring_desc* ring = (struct ring_desc*)REGISTER(NvRegTxRingPhysAddr);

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
    struct ring_desc* ring = (struct ring_desc*)REGISTER(NvRegRxRingPhysAddr);

    if (ring == NULL || (REGISTER(NvRegReceiverControl) & NVREG_RCVCTL_START) == 0 || (ring[card.rxIndex].Flags & NV_RX_AVAIL) == 0) {
        return false;
    }
    memset((void*)ring[card.rxIndex].PacketBuffer, content, FRAME_SIZE);
    ring[card.rxIndex].Length = FRAME_SIZE;
    ring[card.rxIndex].Flags  = NV_RX_DESCRIPTORVALID;
    card.rxIndex              = (card.rxIndex + 1) % RX_RING;
    return true;
}

static uint32_t readRegister(uint32_t address) {
    return REGISTER(address - 0xFEF00000);
}

static void writeRegister(uint32_t value, uint32_t address) {
    const uint32_t offset = address - 0xFEF00000;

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
    case NvRegUnknownSetupReg3:
        REGISTER(NvRegUnknownSetupReg5) = NVREG_UNKSETUP5_BIT31;
        break;
    case NvRegMIIStatus:
        return; // Clears it
    case NvRegMIIControl:
        value &= ~NVREG_MIICTL_INUSE;
        if ((value & NVREG_MIICTL_WRITE) == 0) {
            switch (value & 0x1F) {
            case MII_BMSR:
                REGISTER(NvRegMIIData) = card.hasLink ? LINK_UP : 0;
                break;
            case MII_ADVERTISE:
            case MII_LPA:
                REGISTER(NvRegMIIData) = LPA_100FULL;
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

static uint32_t fakeTicks(void) {
    return card.time / 100 * 358;
}

static int fakeFindCard(void) {
    card.probeCount++;
    return card.exists;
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
    card.exists  = true;
    card.hasLink = true;
    setMac();
    found   = 0;
    running = 0;
}

static void sendPacket(char content) {
    char data[FRAME_SIZE];

    memset(data, content, sizeof(data));
    eth_transmit("\xFF\xFF\xFF\xFF\xFF\xFF", 0x800, sizeof(data), data);
}

static bool canReceive(uint8_t content) {
    char buffer[ETH_FRAME_LEN];
    int  length = 0;

    return receivePacket(content) && eth_poll_into(buffer, &length) && length == FRAME_SIZE && (uint8_t)buffer[50] == content;
}

static void testSessions(void) {
    startTest("Network: started and stopped several times");
    start();
    for (int i = 0; i < 5; i++) {
        CHECK(eth_start());
        CHECK(eth_start()); // Already running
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
    static uint8_t oldBuffers[sizeof(rxb)];
    char           buffer[ETH_FRAME_LEN];
    int            length;

    startTest("Network: a stopped card leaves the RAM alone");
    start();
    eth_stop(); // Never started
    CHECK(eth_poll_into(buffer, &length) == 0);

    CHECK(eth_start());
    CHECK(receivePacket(1)); // Nobody reads this one
    eth_stop();
    memcpy(oldBuffers, rxb, sizeof(rxb));
    CHECK(receivePacket(2) == false);
    CHECK(memcmp(oldBuffers, rxb, sizeof(rxb)) == 0);
    CHECK(eth_poll_into(buffer, &length) == 0);

    sendPacket(3);
    fakeDelay(1000000);
    CHECK(card.sentCount == 0);

    setMac(); // "Restart XBlast OS" does it
    CHECK(eth_start() && isMacCorrect());
    CHECK(canReceive(4));
}

static void testNoLink(void) {
    uint32_t startTime;

    startTest("Network: no cable or no card");
    start();
    card.hasLink = false;
    CHECK(eth_start());
    sendPacket(1);
    startTime = card.time;
    eth_stop();
    CHECK(card.time - startTime < 100000);
    CHECK((REGISTER(NvRegReceiverControl) | REGISTER(NvRegTransmitterControl)) == 0);

    card.hasLink = true;
    CHECK(eth_start());
    sendPacket(2);
    fakeDelay(1000);
    CHECK(card.sentCount == 1 && card.lastSent[50] == 2); // Not the old one
    eth_stop();

    start();
    card.exists = false;
    CHECK(eth_start() == 0);
    eth_stop();
    card.exists = true;
    CHECK(eth_start() && canReceive(5));
    eth_stop();
}

void testNetwork(void) {
    testSessions();
    testStopped();
    testNoLink();
}
