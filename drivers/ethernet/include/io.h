// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef ETHERBOOT_IO_H
#define ETHERBOOT_IO_H

#include <stdint.h>


/* Amount of relocation etherboot is experiencing */
extern const uint32_t  virt_offset;

/* Don't require identity mapped physical memory,
 * osloader.c is the only valid user at the moment.
 */
static inline uint32_t virt_to_phys(volatile const void* virt_addr) {
    return ((uint32_t)virt_addr) + virt_offset;
}

/* virt_to_bus converts an addresss inside of etherboot [_start, _end]
 * into a memory access cards can use.
 */
#define virt_to_bus virt_to_phys


/*
 * readl/writel() are used to access memory mapped devices. On some
 * architectures the memory mapped IO stuff needs to be accessed
 * differently. On the x86 architecture, we just read/write the
 * memory location directly.
 */
#define readl(addr) (*(volatile uint32_t*)(addr))

#define writel(b, addr) ((*(volatile uint32_t*)(addr)) = (b))

/*
 * Force strict CPU ordering.
 * And yes, this is required on UP too when we're talking
 * to devices.
 *
 * For now, "wmb()" doesn't actually do anything, as all
 * Intel CPU's follow what Intel calls a *Processor Order*,
 * in which all writes are seen in the program order even
 * outside the CPU.
 *
 * I expect future Intel CPU's to have a weaker ordering,
 * but I'd also expect them to finally get their act together
 * and add some real memory barriers if so.
 *
 * Some non intel clones support out of order store. wmb() ceases to be a
 * nop for these.
 */

#define mb()  __asm__ __volatile__("lock; addl $0,0(%%esp)" : : : "memory")
#define wmb() mb();

#endif /* ETHERBOOT_IO_H */
