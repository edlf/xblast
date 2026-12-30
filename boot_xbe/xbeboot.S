// SPDX-License-Identifier: GPL-2.0-or-later

// Loader of the XBE: unpacks XBlast OS and starts it.
// Made from the Xbox Linux XBE Bootloader
//
//  Copyright (C) 2002 Michael Steil & anonymous
//
// Xbox is a trademark or registered trademark of Microsoft Corporation.
// No relationship between the author(s) and Microsoft Corporation exists or is
// implied.

#include "../include/memory_layout.h"

// Constants

// Size of a page on x86
#define PAGE_SIZE                 4096
// Win32 read/write protection mode.  x86 has no flag for executability.
#define PAGE_READWRITE            4
// Memory for the unpacked XBlast OS
#define OS_MEMORY_SIZE            0x00400000
// Lowest physical address where it can be unpacked. It's copied to CODE_LOC_START after that
#define MIN_UNPACK_ADDRESS        0x00500000
// Size of memory on a retail XBOX unit
#define RETAIL_RAM_SIZE           0x04000000
// Reserve pages in address space
#define MEM_RESERVE               0x00002000
// Commit physical memory to pages
#define MEM_COMMIT                0x00001000
// CR0 bit to enable paging
#define CR0_ENABLE_PAGING         0x80000000

// Uncomment to show the steps of the loader on the screen. Expects 640 pixels per line and 32 bit color.
// #define DebugOut

#ifdef DebugOut
#define FRAMEBUFFER 0xF0040240
#define TEXTBUFFER  (FRAMEBUFFER + 80 * 640 * 4)
#endif

    .code32

    .text
// This includes a minimal XBE header. It's not complete, i.e. software that wants
// to decode the header, such as "xbedump" (or probably Microsoft's certification
// tools) are likely to fail, but it is a valid header for the Xbox kernel.
#include "xbe.S"

    .org 0x1000
section_1_start: // this should be 0x11000
// kernel thunk table
MmAllocateContiguousMemoryEx:
    .long 0x80000000 + 166
MmGetPhysicalAddress:
    .long 0x80000000 + 173
NtAllocateVirtualMemory:
    .long 0x80000000 + 184

    .long 0 // end of table

    .org 0x1080
compressedOSStart:
    .long 0x3000 // In the XBE file
compressedOSSize:
    .long 0x00060000 // Imagebld replaces this with the real size

    .org 0x1100
entry: // this should be 0x11100

    .globl _start
    .intel_syntax noprefix
_start:
    // ebx and ecx are the text position of DebugOut. The kernel functions may change them, so they are saved around calls.

#ifdef DebugOut
    mov     ebx, 0 // x position
    mov     ecx, 0 // y position

    lea     esi, text1
    mov     eax, MmAllocateContiguousMemoryEx
    call    strhexout

    lea     esi, text2
    mov     eax, MmGetPhysicalAddress
    call    strhexout

    lea     esi, text3
    mov     eax, NtAllocateVirtualMemory
    call    strhexout

    lea     esi, textCompressedOS
    mov     eax, offset compressedOS
    call    strhexout
#endif

    // 1. use MmAllocateContiguousMemoryEx to allocate physical memory
    //    somewhere between 5 and 32 MB, to unpack XBlast OS
    push    ebx
    push    ecx

    push    PAGE_READWRITE
    push    0
    push    RETAIL_RAM_SIZE / 2 - 1
    push    MIN_UNPACK_ADDRESS
    push    (OS_MEMORY_SIZE)
    call    dword ptr [MmAllocateContiguousMemoryEx]
    mov     [unpackedOS], eax

    pop     ecx
    pop     ebx

#ifdef DebugOut
    push    eax
    lea     esi, textUnpackedOS
    call    strhexout
    pop     eax // unpackedOS
#endif

    // 2. MmGetPhysicalAddress that memory
    push    ebx
    push    ecx

    push    dword ptr [unpackedOS]
    call    dword ptr [MmGetPhysicalAddress]
    mov     [unpackedOSPhysical], eax

    pop     ecx
    pop     ebx

#ifdef DebugOut
    lea     esi, textUnpackedOSPhysical
    call    strhexout
#endif

    // 3. unpack XBlast OS there. See unpack.c

    push    ecx

    push    (OS_MEMORY_SIZE)
    push    dword ptr [unpackedOS]
    push    dword ptr [compressedOSSize]
    push    offset compressedOS
    cld
    call    unpackLZMA
    add     esp, 16

    pop     ecx

    test    eax, eax // damaged file
    jz      showError

    // 4. use MmAllocateContiguousMemoryEx to allocate 4096 bytes of memory
    //      for the boot loader between 16 MB and 32 MB (virtual memory should
    //      be unallocated there)
    push    ebx
    push    ecx

    push    PAGE_READWRITE
    push    16
    push    RETAIL_RAM_SIZE / 2
    push    RETAIL_RAM_SIZE / 4
    push    PAGE_SIZE
    call    dword ptr [MmAllocateContiguousMemoryEx]
    mov     [bootloader], eax

    pop     ecx
    pop     ebx

#ifdef DebugOut
    lea     esi, textBootloader
    call    strhexout
#endif

    // 5. use MmGetPhysicalAddress on that
    push    ebx
    push    ecx

    push    dword ptr [bootloader]
    call    dword ptr [MmGetPhysicalAddress]
    mov     [bootloaderPhysical], eax

    pop     ecx
    pop     ebx

#ifdef DebugOut
    lea     esi, textBootloaderPhysical
    call    strhexout
#endif

    // 6. use NtAllocateVirtualMemory to allocate virtual memory at that virtual address
    //    NtAllocateVirtualMemory(
    //        (PVOID*) &bootloaderPhysical,
    //              (ULONG) 0,
    //        (PULONG) &ptr_PAGE_SIZE,
    //        (ULONG) MEM_RESERVE | MEM_COMMIT,
    //        (ULONG) PAGE_READWRITE);

    push    ebx
    push    ecx

    push    PAGE_READWRITE
    push    MEM_RESERVE + MEM_COMMIT // sum = 3000
    push    offset ptr_PAGE_SIZE
    push    0 // 0 is used when the caller determines address
    push    offset bootloaderPhysical
    call    dword ptr [NtAllocateVirtualMemory]

    pop     ecx
    pop     ebx

#ifdef DebugOut
    lea     esi, textAllocateVirtual
    call    strhexout
#endif

    // 7. put a copy of the boot loader at both #4 and #6's memory

    // Copy to #4
    cld
    mov     esi, offset blentry
    mov     edi, [bootloader]
    mov     ecx, PAGE_SIZE / 4
    rep movsb

    // Copy to #6
    // The bootloaderPhysical looks strange, but it's correct.  It was made into
    // a virtual address by NtAllocateVirtualMemory.

    mov     esi, offset blentry
    mov     edi, [bootloaderPhysical]
    mov     ecx, PAGE_SIZE / 4
    rep movsb

    mov     esi, dword ptr [unpackedOSPhysical]

    mov     edx, [bootloaderPhysical]; // we'll need it again later
    mov     ecx, edx;
    sub     ecx, offset blentry;

    // construct jmp to new CS
    mov     eax, ecx
    add     eax, offset newloc
    mov     ebx, ecx
    add     ebx, offset ptr_newloc
    mov     [ebx], eax
    add     ebx, 0x80000000 // change physical page, too
    mov     [ebx], eax

    jmp     edx;

// this is the bootloader code

// ecx = ("blentry" in real memory) - (blentry in original memory)
// esi = unpackedOSPhysical
blentry:
    cli;
    // turn off paging
    mov     eax, cr0
    and     eax, 0xFFFFFFFF - CR0_ENABLE_PAGING
    mov     cr0, eax

    xor     eax, eax // flush the TLB
    mov     cr3, eax
    // setup
    // put position if gdt into gdt_48_base
    mov     eax, ecx
    add     eax, offset bootloader_gdt
    mov     ebx, ecx
    add     ebx, offset gdt_48_base
    mov     [ebx], eax

    // load new gdt/ldt/idt
    mov     eax, ecx
    add     eax, offset idt_48
    lidt    [eax]
    mov     eax, ecx
    add     eax, offset gdt_48
    lgdt    [eax]
    xor     eax, eax
    lldt    ax

    // initialize segment registers
    mov     ax, 0x0010
    mov     ds, ax
    mov     es, ax
    mov     fs, ax
    mov     gs, ax
    mov     ss, ax

    // jmp to new location
    .byte 0xea //  = ljmp
ptr_newloc:
    .long 0
    .word 0x0008

newloc:
    // copy XBlast OS to its final position
    mov     edi, CODE_LOC_START
    mov     ecx, OS_MEMORY_SIZE
    rep movsb

    // turn off the interrupts
    cli

    // jump to the first byte of XBlast OS, see BootStartup.S
    .byte 0xea //  = ljmp

    .long CODE_LOC_START
    .word 0x0008

showError:
// Flashes the LEDs and stops. Can also be used to check whether the code reaches a certain point
#define LED_RED_C0   0x80
#define LED_RED_C1   0x40
#define LED_RED_C2   0x20
#define LED_RED_C3   0x10
#define LED_GREEN_C0 0x08
#define LED_GREEN_C1 0x04
#define LED_GREEN_C2 0x02
#define LED_GREEN_C3 0x01
    mov     dx, 0xc004
    mov     al, 0x20
    out     dx, al
    mov     dx, 0xc008
    mov     al, 8
    out     dx, al
    mov     dx, 0xc006
    mov     al, LED_RED_C0+LED_GREEN_C1+LED_RED_C2+LED_GREEN_C2
    out     dx, al
    mov     dx, 0xc000
    in      ax, dx
    out     dx, al
    mov     dx, 0xc002
    mov     al, 0x1a
    out     dx, al

    mov     eax, 1000000
errorWait:
    dec     eax
    jne     errorWait

    mov     dx, 0xc004
    mov     al, 0x20
    out     dx, al
    mov     dx, 0xc008
    mov     al, 7
    out     dx, al
    mov     dx, 0xc006
    mov     al, 1
    out     dx, al
    mov     dx, 0xc000
    in      ax, dx
    out     dx, al
    mov     dx, 0xc002
    mov     al, 0x1a
    out     dx, al
errorEnd:
    jmp     errorEnd

    // taken from linux/arch/i386/boot/boot.S
    // SS entry was added
    .align 16
bootloader_gdt:
    // 0000 (dummy)
    .word 0, 0, 0, 0 // dummy

    // 0008 (code segment)
    .word 0xFFFF // 4Gb - (0x100000*0x1000 = 4Gb)
    .word 0      // base address = 0
    .word 0x9A00 // code read/exec
    .word 0x00CF // granularity = 4096, 386
                 //  (+5th nibble of limit)

    // 0010 (data segment)
    .word 0xFFFF // 4Gb - (0x100000*0x1000 = 4Gb)
    .word 0      // base address = 0
    .word 0x9200 // data read/write
    .word 0x00CF // granularity = 4096, 386
                 //  (+5th nibble of limit)

    .align 8
idt_48:
    .word 0    // idt limit = 0
    .word 0, 0 // idt base = 0L
    .align 8
gdt_48:
    .word 0x8000 // GDT limit=2048, 256 entries
gdt_48_base:
    .long 0 // GDT base

#ifdef DebugOut
// esi: text, eax: number to show after it
strhexout:
    push    eax
    call    strout
    pop     eax
    call    hexout32
cr:
    mov     al, 0xa
    jmp     chrout

strout:
    // esi: text
    // ebx: x position (will be updated)
    // ecx: y position (will be updated)
    mov     eax, 0
    lodsb // char
    test    al, al
    je      charend
    call    chrout
    jmp     strout
charend:
    ret

hexout32:
    push    eax
    shr     eax, 16
    call    hexout16
    pop     eax
    and     eax, 0xFFFF
hexout16:
    push    eax
    mov     al, ah
    call    hexout8
    pop     eax
hexout8:
    push    eax
    shr     al, 4
    call    hexout4
    pop     eax
    and     al, 0xF
hexout4:
    cmp     al, 10
    jb      hexoutd
    add     al, 'A' - 10
    jmp     chrout
hexoutd:
    add     al, '0'
chrout:
    // eax: character
    // ebx: x position (will be updated)
    // ecx: y position (will be updated)
    cmp     al, 0x0a // lf?
    jne     nlf
    mov     ebx, 0
    inc     ecx
    ret
nlf:
    pusha
    and     eax, 0xff // avoid font overflow
    shl     eax, 4    // index to character
    lea     esi, font[eax]

    mov     eax, ebx // x position
    shl     eax, 5   // index to screen line
    lea     edi, TEXTBUFFER[eax]

    mov     eax, ecx // y position
    mov     ebx, 0xA000
    mul     ebx
    add     edi, eax

    mov     ecx, 16
fl1:
    lodsb
    push    ecx
    mov     ecx, 8
fl2:
    shl     al, 1
    push    eax
    mov     eax, 0
    jnc     f2
    dec     eax
f2:
    stosd
    pop     eax
    loop    fl2
    add     edi, 640*4 - 8*4
    pop     ecx
    loop    fl1
    popa
    // update cursor position
    inc     ebx
    cmp     ebx, 80
    jb      no1
    mov     bx, 0
    inc     cx
no1:
    ret

text1:
    .ascii "MmAllocateContiguousMemoryEx: 0x"
    .byte 0
text2:
    .ascii "MmGetPhysicalAddress: 0x"
    .byte 0
text3:
    .ascii "NtAllocateVirtualMemory: 0x"
    .byte 0
textCompressedOS:
    .ascii "compressedOS: 0x"
    .byte 0
textUnpackedOS:
    .ascii "unpackedOS: 0x"
    .byte 0
textUnpackedOSPhysical:
    .ascii "unpackedOSPhysical: 0x"
    .byte 0
textBootloader:
    .ascii "bootloader: 0x"
    .byte 0
textBootloaderPhysical:
    .ascii "bootloaderPhysical: 0x"
    .byte 0
textAllocateVirtual:
    .ascii "NtAllocateVirtualMemory(...) = 0x"
    .byte 0
#endif // DebugOut

ptr_PAGE_SIZE:
    .long PAGE_SIZE

    // Variables

    .align 4

// Virtual address of the memory for the unpacked XBlast OS
unpackedOS:
    .long 0
// Physical address of unpackedOS
unpackedOSPhysical:
    .long 0
// Virtual address of the bootloader's allocated physical memory
bootloader:
    .long 0
// Physical address of bootloader _and_ virtual address of a second copy
bootloaderPhysical:
    .long 0

#ifdef DebugOut
#include "font.S"
#endif

// compressedOS comes after unpack.c, see xbeboot.ld
