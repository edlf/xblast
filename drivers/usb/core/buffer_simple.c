/* 
 * buffer_simple.c -- replacement for usb/core/buffer.c
 *
 * (c) Georg Acher, georg@acher.org
 *
 */

#include "../usb_wrapper.h"
#define __KERNEL__
#define CONFIG_PCI
#include "hcd.h"

/*------------------------------------------------------------------------*/ 
int hcd_buffer_create (struct usb_hcd *hcd)
{
    return 0;
}
/*------------------------------------------------------------------------*/ 
void hcd_buffer_destroy (struct usb_hcd *hcd)
{
}
/*------------------------------------------------------------------------*/ 
void *hcd_buffer_alloc (
        struct usb_bus          *bus,
        size_t                  size,
        int                     mem_flags,
        dma_addr_t              *dma
)
{
    void *addr = kmalloc(size,0);

    /* Callers use URB_NO_DMA_MAP with this address. The hub status transfer
     * has no buffer at all, and always fails, if it isn't filled in.
     */
    *dma = ((unsigned int)addr) & 0xfffffff;

    return addr;
}
/*------------------------------------------------------------------------*/ 
void hcd_buffer_free (
        struct usb_bus          *bus,
        size_t                  size,
        void                    *addr,
        dma_addr_t              dma
)
{
    kfree(addr);
}

