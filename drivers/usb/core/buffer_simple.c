/*
 * buffer_simple.c -- replacement for usb/core/buffer.c
 *
 * (c) Georg Acher, georg@acher.org
 *
 */

#include "hcd.h"
#include "linux/usb.h"

/*------------------------------------------------------------------------*/
void *hcd_buffer_alloc(
    struct usb_bus *bus,
    size_t          size,
    uint32_t       *dma) {
    void *addr = malloc(size);

    /* Callers use URB_NO_DMA_MAP with this address. The hub status transfer
     * has no buffer at all, and always fails, if it isn't filled in.
     */
    *dma       = dma_address(addr);

    return addr;
}
/*------------------------------------------------------------------------*/
void hcd_buffer_free(
    struct usb_bus *bus,
    size_t          size,
    void           *addr,
    uint32_t        dma) {
    free(addr);
}
