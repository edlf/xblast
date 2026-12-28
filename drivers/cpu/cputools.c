// SPDX-License-Identifier: GPL-2.0-or-later

#include "config.h"
#include "cpu.h"
#include "ioports.h"
#include "lib/time/timeManagement.h"

extern void cpuid(int op, uint32_t* eax, uint32_t* ebx, uint32_t* ecx, uint32_t* edx) {
    // Volatile, as it also updates the microcode revision MSR
    __asm__ __volatile__("pushl %%ebx\n\t"
                         "cpuid\n\t"
                         "movl    %%ebx, %%esi\n\t"
                         "popl    %%ebx\n\t"
                         : "=a"(*eax),
                           "=S"(*ebx),
                           "=c"(*ecx),
                           "=d"(*edx)
                         : "a"(op)
                         : "cc");
}

// One bit set, like the platform masks of the microcode updates. Needs a model 5 or later, so any Xbox CPU.
uint32_t getCPUPlatformMask(void) {
    uint32_t low, high;

    rdmsr(0x17, low, high);
    return 1 << ((high >> 18) & 7);
}

// 0 if no update is loaded.
uint32_t getMicrocodeRevision(void) {
    uint32_t eax, ebx, ecx, edx;
    uint32_t low, high;

    // CPUID only writes the revision if an update is loaded
    wrmsr(0x8B, 0, 0);
    cpuid(1, &eax, &ebx, &ecx, &edx);
    rdmsr(0x8B, low, high);
    return high;
}

extern void intel_interrupts_on() {
    uint32_t low, high;

    /* this is so interrupts work. This is very limited scope --
     * linux will do better later, we hope ...
     */
    rdmsr(0x1b, low, high);
    low &= ~0x800;
    wrmsr(0x1b, low, high);
}

extern void cache_disable(void) {
    uint32_t tmp;

    /* Disable cache */

    /* Write back the cache and flush TLB */
    asm volatile("movl  %%cr0, %0\n\t"
                 "orl  $0x40000000, %0\n\t"
                 "wbinvd\n\t"
                 "movl  %0, %%cr0\n\t"
                 "wbinvd\n\t"
                 : "=r"(tmp) : : "memory");
}

extern void cache_enable(void) {
    uint32_t tmp;

    asm volatile("movl  %%cr0, %0\n\t"
                 "andl  $0x9fffffff, %0\n\t"
                 "movl  %0, %%cr0\n\t"
                 : "=r"(tmp) : : "memory");
}


// Thanks to anyone involved in XBMC for CPU freq code!
static double RDTSC(void) {
    uint32_t a, d;

    rdtsc(a, d);
    return (((uint64_t)a) | (((uint64_t)d) << 32));
}

extern uint32_t getCPUFreq(void) {
    double   Tcpu_fsb, Tcpu_result, Fcpu;
    uint32_t Twin_fsb, Twin_result;
    uint32_t finalResult;

    Tcpu_fsb = RDTSC();
    Twin_fsb = IoInputDword(0x8008);

    wait_ms(200); // TODO: check for consistency

    Tcpu_result = RDTSC();
    Twin_result = IoInputDword(0x8008);


    Fcpu        = (Tcpu_result - Tcpu_fsb);
    Fcpu /= (Twin_result - Twin_fsb);
    Fcpu *= 3.375;
    finalResult = Fcpu;

    return finalResult;
}
