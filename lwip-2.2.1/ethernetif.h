#ifndef LWIP_ETHERNETIF_H
#define LWIP_ETHERNETIF_H

#include "lwip/err.h"
#include "lwip/netif.h"

/* Connects lwIP to the network driver. ethernetif_init is for netif_add(). */
err_t ethernetif_init(struct netif *netif);

/* Passes a received packet to lwIP, if there is one. Has to be called all the time. */
void ethernetif_input(struct netif *netif);

#endif /* LWIP_ETHERNETIF_H */
