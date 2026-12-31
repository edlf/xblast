// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef __CPU_CPU_H__
#define __CPU_CPU_H__

#ifndef __ASSEMBLER__
#include <stdint.h>
#endif

// Registers for rdmsr and wrmsr. The names are the ones of the Intel manual, only longer.
#define MSR_PLATFORM_ID        0x17
#define MSR_APIC_BASE          0x1B
#define MSR_MICROCODE_UPDATE   0x79 // Writing the address of an update loads it
#define MSR_MICROCODE_REVISION 0x8B
#define MSR_MTRR_DEF_TYPE      0x2FF // How memory is cached that isn't in one of the ranges below

// The MTRRs tell how a range of the memory is cached. There are 8 of them, from 0.
#define MSR_MTRR_PHYSBASE(range) (0x200 + (range) * 2) // Where it starts, and the type
#define MSR_MTRR_PHYSMASK(range) (0x201 + (range) * 2) // How big it is

#define APIC_BASE_ENABLE 0x800

#ifndef __ASSEMBLER__

#define rdtsc(low, high) \
    __asm__ __volatile__("rdtsc" : "=a"(low), "=d"(high))

#define rdmsr(msr, val1, val2)                    \
    __asm__ __volatile__("rdmsr"                  \
                         : "=a"(val1), "=d"(val2) \
                         : "c"(msr))

#define wrmsr(msr, val1, val2)              \
    __asm__ __volatile__("wrmsr"            \
                         : /* no outputs */ \
                         : "c"(msr), "a"(val1), "d"(val2))


static inline void enableInterrupts(void) {
    __asm__ __volatile__("sti" : : : "memory");
}

// Returns what restoreInterrupts() needs. They stay disabled after that if they already were before.
static inline uint32_t disableInterrupts(void) {
    uint32_t flags;

    __asm__ __volatile__("pushfl; popl %0; cli" : "=r"(flags) : : "memory");
    return flags;
}

static inline void restoreInterrupts(uint32_t flags) {
    __asm__ __volatile__("pushl %0; popfl" : : "r"(flags) : "memory", "cc");
}

void     disableAPIC(void);
void     cache_disable(void);
void     cache_enable(void);
void     cpuid(int op, uint32_t* eax, uint32_t* ebx, uint32_t* ecx, uint32_t* edx);
uint32_t getCPUFreq(void);
uint32_t getCPUPlatformMask(void);
uint32_t getMicrocodeRevision(void);
void     loadMicrocodeUpdate(void);

#endif // __ASSEMBLER__

#endif
