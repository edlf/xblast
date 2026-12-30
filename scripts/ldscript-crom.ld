/* SPDX-License-Identifier: GPL-2.0-or-later */

/*
 * loader script
 */

OUTPUT_FORMAT ("elf32-i386");
OUTPUT_ARCH(i386);
MEMORY
{
	ram (rwx) : ORIGIN = 0, LENGTH = 60M
	rom (rx)  : ORIGIN = 0x03800000, LENGTH = 4M
}

LOW_ROM = 0x03800000; /* 56MB. Where the loader unpacks it, same as CODE_LOC_START in memory_layout.h. */
FRAMEBUFFER = 0x03C00000; /* 60MB */

SECTIONS {
	/* ROM allocations */
	.text LOW_ROM : AT ( 0 ){
		*/BootStartup.o(.text); /* The loader jumps to the start */
		*(.text);
		*(.text.*)
	}

	.rodata (LOW_ROM + SIZEOF(.text)) : AT (SIZEOF(.text)) {
		*(.rodata);
		*(.rodata.str1.1);
		*(.rodata.str1.4);
		*(.rodata.str1.32);
		*(.rodata.cst4);
		*(.rodata.cst8);
		*(.rodata.cst16);
	}

	/* RAM allocations */
	.data (LOW_ROM + SIZEOF(.text) + SIZEOF(.rodata)) : AT( SIZEOF(.text) + SIZEOF(.rodata) ) {
		*(.data);
		*(.data.*);
		*(.sdata);
		*(.sdata2);
		*(.got);
		*(.got.*);
	}

	/* the data (initialized globals) is moved to ram by the startup code */
	.bss (LOW_ROM + SIZEOF(.text) + SIZEOF(.rodata) + SIZEOF(.data)) : AT( SIZEOF(.text) + SIZEOF(.rodata) + SIZEOF(.data)) {
		BSS_BASE = .;
		*(.bss)
		*(.sbss)
		*(COMMON)
		BSS_END = .;
	}

	ASSERT (BSS_END <= FRAMEBUFFER, "The image and its variables must end before the video memory")

	_end_complete_rom = SIZEOF(.text) + SIZEOF(.rodata) + SIZEOF(.data) + SIZEOF(.bss);

	/DISCARD/ : { *(.eh_frame) }
}

BSS_SIZE = BSS_END - BSS_BASE;
BSS_SIZE_L = BSS_SIZE / 4;

