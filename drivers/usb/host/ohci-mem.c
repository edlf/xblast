// SPDX-License-Identifier: GPL-1.0-or-later

/*
 * OHCI HCD (Host Controller Driver) for USB.
 *
 * (C) Copyright 1999 Roman Weissgaerber <weissg@vienna.at>
 * (C) Copyright 2000-2002 David Brownell <dbrownell@users.sourceforge.net>
 */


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


/* ohci "done list" processing needs this mapping */
static inline struct td*
dma_to_td(uint32_t td_dma) {
    struct td* td;

    td_dma &= TD_MASK;
    td = ohci.td_hash[TD_HASH_FUNC(td_dma)];
    while (td && td->td_dma != td_dma) {
        td = td->td_hash;
    }
    return td;
}

/* TDs ... */
static struct td*
td_alloc(void) {
    uint32_t   dma;
    struct td* td;

    td = malloc(sizeof *td);
    if (td) {
        dma = dma_address(td);
        /* in case hc fetches it, make it look dead */
        memset(td, 0, sizeof *td);
        td->hwNextTD = dma;
        td->td_dma   = dma;
        /* hashed in td_fill */
    }
    return td;
}

static void
td_free(struct td* td) {
    struct td** prev = &ohci.td_hash[TD_HASH_FUNC(td->td_dma)];

    while (*prev && *prev != td) {
        prev = &(*prev)->td_hash;
    }
    if (*prev) {
        *prev = td->td_hash;
    } else if ((td->hwINFO & TD_DONE) != 0) {
        usbprintk("no hash for td %p\n", td);
    }
    free(td);
}


/* EDs ... */
static struct ed*
ed_alloc(void) {
    uint32_t   dma;
    struct ed* ed;

    ed = malloc(sizeof *ed);
    if (ed) {
        dma = dma_address(ed);
        memset(ed, 0, sizeof(*ed));
        INIT_LIST_HEAD(&ed->td_list);
        ed->dma = dma;
    }
    return ed;
}

static void
ed_free(struct ed* ed) {
    free(ed);
}
