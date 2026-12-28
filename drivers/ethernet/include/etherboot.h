// SPDX-License-Identifier: GPL-2.0-or-later

#include "lib/cromwell/cromString.h"
#include "osdep.h"
#include "xblast/modchip/xblastDebug.h"

#include "if_ether.h"

// #define TFTM_DEBUG
#ifdef TFTM_DEBUG
#define dprintf(x) debugSPIPrint x
#else
#define dprintf(x)
#endif

extern void udelay(uint32_t usecs);
extern int  find_card(void);

#define printf printk
