// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef NIC_H
#define NIC_H

#include "osdep.h"

/*
 *	Structure filled in by forcedeth_probe and passed to other driver
 *	functions.
 */
struct nic {
    void(*disable) P((struct nic*));
    int(*poll) P((struct nic*));
    void(*transmit) P((struct nic*, const char* d,
                       uint32_t t, uint32_t s, const char* p));
    uint8_t* node_addr;
    uint8_t* packet;
    uint32_t packetlen;
    int(*restart) P((struct nic*)); /* after disable, without looking for the card again */
};


extern struct nic nic;
extern int        forcedeth_probe(struct nic* nic); /* Returns 0 if there is no card */
extern int        eth_start(void);
extern void       eth_stop(void);
extern int        eth_poll(void);
extern void       eth_transmit(const char* d, uint32_t t, uint32_t s, const void* p);
#endif /* NIC_H */
