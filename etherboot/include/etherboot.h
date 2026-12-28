#include "etherboot_config.h"
#include "lib/LPCMod/xblastDebug.h"
#include "lib/cromwell/cromString.h"
#include "osdep.h"

#include "if_ether.h"

// #define TFTM_DEBUG
#ifdef TFTM_DEBUG
#define dprintf(x) debugSPIPrint x
#else
#define dprintf(x)
#endif

#define ARP_CLIENT  0
#define ARP_SERVER  1
#define ARP_GATEWAY 2
#define MAX_ARP     ARP_GATEWAY + 1

struct arptable_t {
    // in_addr ipaddr;
    uint8_t node[6];
};

struct rom_info {
    unsigned short rom_segment;
    unsigned short rom_length;
};

extern void udelay(unsigned int usecs);

#define printf printk
