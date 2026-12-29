// SPDX-License-Identifier: GPL-2.0-or-later

/*
 *  BIOS ROM Startup Assembler
 */

#include "consts.h"
#include "memory_layout.h"

    .code32

    .section .text, "ax"
    .org 0x00
    jmp     start_linux

    .global XBlastConfig
XBlastConfig:
    .org 0x0c
    // Space for the SHA1 checksum
    .org 0x20

    // The Value positions are fixed, do not change them, used everywhere
    .long 0x0               // 0x20 if XBE, then this bit is 0, if rom mode, the bit is set to 1 by the Startuploader
    .long 0x0               // 0x24 free
    .long 0x0               // 0x28 free
    .long 0x0               // 0x2C free
    .long 0x0               // 0x30 free
    .long _end_complete_rom // 0x34 free
    .long 0x0               // 0x38 free
    .long 0x0               // free

    .align 16
tableGdt:
    .byte 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 // 0x00 dummy
    .byte 0xff, 0xff, 0x00, 0x00, 0x00, 0x9a, 0xcf, 0x00 // 0x08 code32
    .byte 0xff, 0xff, 0x00, 0x00, 0x00, 0x9a, 0xcf, 0x00 // 0x10 code32
    .byte 0xff, 0xff, 0x00, 0x00, 0x00, 0x92, 0xcf, 0x00 // 0x18 data32
    .byte 0xff, 0xff, 0x00, 0x00, 0x00, 0x9a, 0x8f, 0x00 // 0x20 code16 (8f indicates 4K granularity, ie, huge limit)
    .byte 0xff, 0xff, 0x00, 0x00, 0x00, 0x92, 0x8f, 0x00 // 0x28 data16

tableGdtDescriptor:
    // This is the GDT header having 8 bytes
    .word tableGdtDescriptor-tableGdt // 30 byte GDT
    .long GDT_LOC                     // GDT located at 0xA0000
    .word 0                           // Padding
tableGdtEnd:

    .align 16
tableIdtDescriptor:

    .word 2048
    .long IDT_LOC // IDT located at 0xB0000
    .word 0       // fill Word, so we get aligned again

    // We are dword aligned now

    .align 16
    .globl start_linux
start_linux:

    // Make SURE the IRQs are turned off
    cli

    // kill the cache  = Disable bit 30 + 29 = CD + NW
    // CD = Cache Disable (disable = 1)
    // NW Not write through (disable = 1)
    // mov %cr0, %eax
    // orl $0x60000000, %eax
    mov     $0x60010033, %eax
    mov     %eax, %cr0
    wbinvd

    // Flush the TLB
    xor     %eax, %eax
    mov     %eax, %cr3

    // We kill the Local Descriptor Table
    xor     %eax, %eax
    lldt    %ax

    // DR6/DR7: Clear the debug registers
    xor     %eax, %eax
    mov     %eax, %dr6
    mov     %eax, %dr7
    mov     %eax, %dr0
    mov     %eax, %dr1
    mov     %eax, %dr2
    mov     %eax, %dr3

    // IMPORTANT!  Linux expects the GDT located at a specific position,
    // 0xA0000, so we have to move it there.

    // Copy the GDT to its final location
    movl    $GDT_LOC, %edi
    movl    $tableGdt, %esi
    movl    $(tableGdtEnd-tableGdt)/4, %ecx
    rep movsl

    // Load the new GDT
    lgdt    GDT_LOC+(tableGdtDescriptor-tableGdt)

    // Kill the LDT, if any
    xor     %eax, %eax
    lldt    %ax

    // Reload CS as 0010 from the new GDT using a far jump
    .byte 0xEA // jmp far 0010:reload_cs
    .long reload_cs
    .word 0x0010
    .align 16
reload_cs:

    // CS is now a valid entry in the GDT.  Set SS, DS, and ES to valid
    // descriptors, but clear FS and GS as they are not necessary.

    // Set SS, DS, and ES to a data32 segment with maximum limit.
    movw    $0x0018, %ax
    mov     %eax, %ss
    mov     %eax, %ds
    mov     %eax, %es

    // Clear FS and GS
    xor     %eax, %eax
    mov     %eax, %fs
    mov     %eax, %gs

    // Set the stack pointer to give us a valid stack
    movl    $STACK_TOP, %esp

    // Clear out .bss
    xor     %eax, %eax
    mov     $BSS_SIZE_L, %ecx
    mov     $BSS_BASE, %edi
    rep stosl

    // We clear the IDT in RAM   (IDT located @  0xb0000 )
    xor     %eax, %eax
    movl    $0x5000/4, %ecx
    movl    $IDT_LOC, %edi
    rep stosl
    wbinvd

    // We load the Interrupt Descriptor Table
    lidt    tableIdtDescriptor

    // FPU SETUP
    xor     %eax, %eax
    xor     %edx, %edx
    xor     %ecx, %ecx

    clts
    fninit

    // SSE SETUP
    // The compiler uses it, and it is off after a reset. Only the Xbox kernel turns it on, so the XBE works without this.
    mov     %cr4, %eax
    orl     $0x600, %eax // OSFXSR + OSXMMEXCPT
    mov     %eax, %cr4
    pushl   $0x1f80 // Default value, all exceptions masked
    ldmxcsr (%esp)
    popl    %eax

    xor     %eax, %eax
    xor     %edx, %edx
    xor     %ecx, %ecx

    // We flush the TLB
    mov     %cr3, %eax
    mov     %eax, %cr3

    // Clear Mmeory Type register
    movl    $0x2ff, %ecx
    xor     %eax, %eax
    xor     %edx, %edx
    wrmsr

    // MTRR for RAM
    // from address 0, Writeback Caching, 128MB range
    movl    $0x200, %ecx
    movl    $0x00000000, %edx
    movl    $0x00000006, %eax // == WB_CACHE == 6
    // movl $0x00000004, %eax // Temporary, as USB development
    wrmsr

    // MASK0 set to 0xf8000[000] == 128M
    movl    $0x201, %ecx
    movl    $0x0000000f, %edx
    movl    $0xf8000800, %eax
    wrmsr

    // MTRR for shadow RAM
    // from address 0xf0000000, Write-combining Caching, 128MB range
    movl    $0x202, %ecx
    movl    $0x00000000, %edx
    movl    $0xf0000001, %eax // Write-Combining == 1
    wrmsr

    // MASK0 set to 0xf8000[000] == 128M
    movl    $0x203, %ecx
    movl    $0x0000000f, %edx
    movl    $0xf8000800, %eax
    wrmsr

    // MTRR for FLASH
    movl    $0x204, %ecx
    movl    $0x00000000, %edx
    movl    $0xFff00000, %eax // We set to Uncacheable
    wrmsr

    movl    $0x205, %ecx
    movl    $0x0000000f, %edx
    movl    $0xfff00800, %eax
    wrmsr

    xor     %eax, %eax
    xor     %edx, %edx

    movl    $0x206, %ecx // IA32_MTRR_PHYS Base 3
    wrmsr
    movl    $0x207, %ecx // IA32_MTRR_PHYS_MASK 3
    wrmsr

    movl    $0x208, %ecx // IA32_MTRR_PHYS Base 4
    wrmsr
    movl    $0x209, %ecx // IA32_MTRR_PHYS_MASK 4
    wrmsr

    movl    $0x20a, %ecx // IA32_MTRR_PHYS Base 5
    wrmsr
    movl    $0x20b, %ecx // IA32_MTRR_PHYS_MASK 5
    wrmsr

    movl    $0x20c, %ecx // IA32_MTRR_PHYS Base 6
    wrmsr
    movl    $0x20d, %ecx // IA32_MTRR_PHYS_MASK 6
    wrmsr

    movl    $0x20e, %ecx // IA32_MTRR_PHYS Base 7
    wrmsr
    movl    $0x20f, %ecx // IA32_MTRR_PHYS_MASK 7
    wrmsr

    // Ok, we tell now the processor, we finished Memory Type definitions
    // We set the Default Memory Type in the Box now to Type == 0 .. Means UC .. Uncacheable

    movl    $0x2ff, %ecx
    xor     %edx, %edx
    movl    $0x800, %eax // Enable MTRRs
    wrmsr

    mov     %eax, %eax // Flush the TLB    and resets it
    mov     %eax, %cr3
    wbinvd

    /* turn on normal cache */
    //  bit 30 + 29 = CD + NW
    // CD = Cache Disable (disable = 1)
    // NW Not write through (disable = 1)

    // movl %cr0, %eax
    // mov %eax, %ebx
    // andl $0x9fFFffFF,%eax
    // movl %eax, %cr0
    // wbinvd

    // Never returns. It is a call because the compiler expects the stack to be aligned to 16 bytes before one.
    call    BootResetAction
