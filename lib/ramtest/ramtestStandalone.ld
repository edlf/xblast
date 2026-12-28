/* SPDX-License-Identifier: GPL-2.0-or-later */

/*
 * Standalone RAM tester. It is position independent and moves itself around, LOAD_BASE only exists
 * so the Makefile can link it at two addresses and check that both images are identical.
 */

OUTPUT_FORMAT ("elf32-i386");
OUTPUT_ARCH(i386);
ENTRY(_start)

SECTIONS {
    . = LOAD_BASE;

    .image : {
        *(.start);
        *(.text .text.*);
        *(.rodata .rodata.*);
        *(.data .data.*);
        *(.got .got.*);
    }

    /* Not in the binary, XBlast OS clears the whole block before copying it */
    .bss : {
        *(.bss .bss.* COMMON);
    }

    ASSERT((. - LOAD_BASE) <= 0xC000, "No room left for the stack in the RAM tester block.")

    /DISCARD/ : { *(.eh_frame .note .note.* .comment) }
}
