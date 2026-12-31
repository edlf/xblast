// SPDX-License-Identifier: GPL-1.0-or-later

/*
 * OHCI HCD (Host Controller Driver) for USB.
 *
 * (C) Copyright 1999 Roman Weissgaerber <weissg@vienna.at>
 * (C) Copyright 2000-2002 David Brownell <dbrownell@users.sourceforge.net>
 */

#include "ohci.h"
#include <stdlib.h>

/*
 * There's basically three types of memory:
 *    - data used only by the HCD ... malloc is fine
 *    - async and periodic schedules, shared by HC and HCD ... they have
 *      to be aligned, malloc aligns everything to 256 bytes
 *    - driver buffers, read/written by HC ... the hcd glue or the
 *      device driver provides us with dma addresses
 *
 * There's also "register" data, which is memory mapped.
 * No memory seen by this driver is pagable.
 */

static struct td** td_hash_entry(uint32_t td_dma) {
    return &ohci.td_hash[(td_dma ^ td_dma >> 6) % TD_HASH_SIZE];
}

/* So that dma_to_td() finds it */
void td_remember(struct td* td) {
    struct td** entry = td_hash_entry(td->td_dma);

    td->td_hash       = *entry;
    *entry            = td;
}

/* The controller gives the addresses of the TDs that are done, this is the TD behind one. NULL if it's unknown. */
struct td* dma_to_td(uint32_t td_dma) {
    struct td* td;

    td_dma &= TD_MASK;
    td = *td_hash_entry(td_dma);
    while (td && td->td_dma != td_dma) {
        td = td->td_hash;
    }
    return td;
}

struct td* td_alloc(void) {
    struct td* td = calloc(1, sizeof(*td));

    if (td) {
        /* in case hc fetches it, make it look dead */
        td->td_dma   = dma_address(td);
        td->hwNextTD = td->td_dma;
    }
    return td;
}

void td_free(struct td* td) {
    struct td** prev = td_hash_entry(td->td_dma);

    while (*prev && *prev != td) {
        prev = &(*prev)->td_hash;
    }
    if (*prev) {
        *prev = td->td_hash;
    } else if (td->hwINFO & TD_DONE) {
        usbprintk("no hash for td %p\n", td);
    }
    free(td);
}

struct ed* ed_alloc(void) {
    struct ed* ed = calloc(1, sizeof(*ed));

    if (ed) {
        INIT_LIST_HEAD(&ed->td_list);
        ed->dma = dma_address(ed);
    }
    return ed;
}

void ed_free(struct ed* ed) {
    free(ed);
}
