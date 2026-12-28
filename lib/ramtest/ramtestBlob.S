/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

    .section .rodata
    .global ramtestStandaloneStart
    .global ramtestStandaloneEnd
    .align 16
ramtestStandaloneStart:
    .incbin RAMTEST_STANDALONE_BIN
ramtestStandaloneEnd:

    .section .note.GNU-stack, "", @progbits
