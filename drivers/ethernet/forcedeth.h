// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef DRIVERS_ETHERNET_FORCEDETH_H_
#define DRIVERS_ETHERNET_FORCEDETH_H_

#include <stdbool.h>
#include <stdint.h>

// The network card. lwIP uses it through ethernetif.c

typedef enum {
    EthernetStart_Busy, // Call it again
    EthernetStart_Done,
    EthernetStart_NoCard,
    EthernetStart_InvalidMac
} EthernetStart;

// One short step, the whole start takes more than half a second. A link isn't needed, it may come up later.
EthernetStart eth_start(void);

// Whether a cable is connected. Only changes in eth_poll_into().
bool          eth_has_link(void);

// The card doesn't access the RAM after this, and nothing is sent until eth_start()
void          eth_stop(void);

// Returns 1 if a packet was received, with its header. The buffer needs room for 1514 bytes.
// Has to be called regularly, it also checks the cable.
int           eth_poll_into(char* buffer, int* length);

// The size is without the header. Up to 1536 bytes with it.
void          eth_transmit(const char* destination, uint32_t type, uint32_t size, const void* data);

// The MAC address, after eth_start()
extern char   forcedeth_hw_addr[6];

#endif /* DRIVERS_ETHERNET_FORCEDETH_H_ */
