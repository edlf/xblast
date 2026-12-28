/**************************************************************************
Etherboot -  Network Bootstrap Program
**************************************************************************/
#include "nic.h"
#include "etherboot.h"


static unsigned char node_addr[ETH_ALEN];

static int           dummy(void *unused __unused) {
    return (0);
}

/* Careful.  We need an aligned buffer to avoid problems on machines
 * that care about alignment.  To trivally align the ethernet data
 * (the ip hdr and arp requests) we offset the packet by 2 bytes.
 * leaving the ethernet data 16 byte aligned.  Beyond this
 * we use memmove but this makes the common cast simple and fast.
 */
static unsigned char packet[ETH_FRAME_LEN + ETH_DATA_ALIGN] __aligned;

struct nic           nic =
    {
        0,                            /* disable */
        (int (*)(struct nic *))dummy, /* poll */
        (void (*)(struct nic *, const char *,
                  unsigned int, unsigned int,
                  const char *))dummy, /* transmit */
        node_addr,                     /* node_addr */
        packet + ETH_DATA_ALIGN,       /* packet */
        0,                             /* packetlen */
        0,                             /* restart */
};


static int found, running;

/* Returns 0 if there is no card. A link isn't needed, it may come up later. */
int        eth_start(void) {
    if (running) {
        return 1;
    }
    if (found) {
        nic.restart(&nic);
    } else if (!forcedeth_probe(&nic)) {
        return 0;
    }
    found   = 1;
    running = 1;
    return 1;
}

/* The card doesn't access the RAM after this, and nothing is sent until eth_start() */
void eth_stop(void) {
    if (running) {
        running = 0;
        nic.disable(&nic);
    }
}

int eth_poll(void) {
    return running && ((*nic.poll)(&nic));
}

int eth_poll_into(char *buf, int *len) {
    if (eth_poll()) {
        *len = nic.packetlen;
        memcpy(buf, nic.packet, nic.packetlen);
        return 1;
    }
    return 0;
}

void eth_transmit(const char *d, unsigned int t, unsigned int s, const void *p) {
    if (running) {
        (*nic.transmit)(&nic, d, t, s, p);
    }
}
