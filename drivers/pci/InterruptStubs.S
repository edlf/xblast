// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * Where the CPU goes for each interrupt and exception, see BootInterruptsWriteIdt().
 * It turns the interrupts off first, and iret gives the flags back to the code that was interrupted.
 */

    .section .text, "ax"

    .macro interruptStub irq
interruptStub\irq:
    pusha
    mov     $\irq, %eax
    jmp     callInterruptHandler
    .endm

    .irp    irq, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15
    interruptStub \irq
    .endr

    // The C code can use the FPU and SSE, and so can the code that was interrupted.
    // ebx is restored by popa. The stack is aligned to 16 bytes, as fxsave and the compiler need.
callInterruptHandler:
    cld
    mov     %esp, %ebx
    sub     $512, %esp
    andl    $0xfffffff0, %esp
    fxsave  (%esp)
    fninit

    sub     $12, %esp
    push    %eax
    call    handleInterrupt
    add     $16, %esp

    fxrstor (%esp)
    mov     %ebx, %esp
    popa
    iret

    .global ignoredInterruptStub
ignoredInterruptStub:
    iret

    // For some exceptions, the CPU pushes an error code: 8, 10 to 14 and 17. The others get a 0 instead, so that the
    // stack is always an ExceptionFrame.
    .macro exceptionStub number
exceptionStub\number:
    .if     ((0x27d00 >> \number) & 1) == 0
    push    $0
    .endif
    push    $\number
    jmp     callExceptionHandler
    .endm

    .irp    number, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19
    exceptionStub \number
    .endr

    // Never returns
callExceptionHandler:
    cld
    mov     %esp, %eax
    andl    $0xfffffff0, %esp
    sub     $12, %esp
    push    %eax
    call    handleException

    .section .rodata

    .align  4
    .global interruptStubs
interruptStubs:
    .irp    irq, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15
    .long   interruptStub\irq
    .endr

    .global exceptionStubs
exceptionStubs:
    .irp    number, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19
    .long   exceptionStub\number
    .endr
