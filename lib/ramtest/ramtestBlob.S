// SPDX-License-Identifier: GPL-2.0-or-later

    .section .rodata
    .global ramtestStandaloneStart
    .global ramtestStandaloneEnd
    .align 16
ramtestStandaloneStart:
    .incbin RAMTEST_STANDALONE_BIN
ramtestStandaloneEnd:

    .section .note.GNU-stack, "", @progbits
