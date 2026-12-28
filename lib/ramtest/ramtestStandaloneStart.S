// SPDX-License-Identifier: GPL-2.0-or-later

#include "ramtestStandalone.h"

    .code32

    // Entry point, both for XBlast OS and each time the tester moves to another block.
    // eax: RamTestParams when coming from XBlast OS, 0 after a move
    .section .start, "ax"
    .global _start
_start:
    cli
    cld
    call    1f
1:  pop     %edx
    sub     $(1b - _start), %edx // Block we are running from
    lea     RAMTEST_BLOCK_SIZE(%edx), %esp
    push    %edx
    push    %eax
    call    ramtestMain

    .section .note.GNU-stack, "", @progbits
