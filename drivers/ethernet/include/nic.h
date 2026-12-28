/*
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License as
 * published by the Free Software Foundation; either version 2, or (at
 * your option) any later version.
 */

#ifndef NIC_H
#define NIC_H

#include "osdep.h"

/*
 *	Structure filled in by forcedeth_probe and passed to other driver
 *	functions.
 */
struct nic {
    void(*disable) P((struct nic *));
    int(*poll) P((struct nic *));
    void(*transmit) P((struct nic *, const char *d,
                       unsigned int t, unsigned int s, const char *p));
    unsigned char *node_addr;
    unsigned char *packet;
    unsigned int   packetlen;
    int(*restart) P((struct nic *)); /* after disable, without looking for the card again */
};


extern struct nic nic;
extern int        forcedeth_probe(struct nic *nic); /* Returns 0 if there is no card */
extern int        eth_start(void);
extern void       eth_stop(void);
extern int        eth_poll(void);
extern void       eth_transmit(const char *d, unsigned int t, unsigned int s, const void *p);
#endif /* NIC_H */
