// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef DRIVERS_ETHERNET_FORCEDETH_H_
#define DRIVERS_ETHERNET_FORCEDETH_H_

#include <stdint.h>

// The network card. lwIP uses it through ethernetif.c

// Returns 0 if there is no card. A link isn't needed, it may come up later.
int         eth_start(void);

// The card doesn't access the RAM after this, and nothing is sent until eth_start()
void        eth_stop(void);

// Returns 1 if a packet was received, with its header. The buffer needs room for 1514 bytes.
// Has to be called regularly, it also checks the cable.
int         eth_poll_into(char* buffer, int* length);

// The size is without the header. Up to 1536 bytes with it.
void        eth_transmit(const char* destination, uint32_t type, uint32_t size, const void* data);

// The MAC address, after eth_start()
extern char forcedeth_hw_addr[6];

#endif /* DRIVERS_ETHERNET_FORCEDETH_H_ */
