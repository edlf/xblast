/* SPDX-License-Identifier: GPL-2.0-or-later */

/*
 * Loader Script for Loading from the .xbe system
 *
 * adapted from the Free Bios project
 * and work by Johan Rydberg and Daniel Kahlin.
 *
 *
 *
 *
 */

OUTPUT_FORMAT ("elf32-i386");
OUTPUT_ARCH(i386);
MEMORY
{
	ram (rwx) : ORIGIN = 0, LENGTH = 64M
	rom (rx)  : ORIGIN = 0x10000, LENGTH = 16M
}

//RAM_BASE = 0x10000; /* overwrite XBE header with variables */

HEADER = 0x10000;
HEADER_LOAD = 0;

SECTIONS {
	/DISCARD/ : { *(.eh_frame) *(.note.*) *(.comment) }


		/* ROM allocations */
	.text ( HEADER ) : AT ( HEADER_LOAD ) {
		_start_text = . ;
		*(.text);
		*(.text.*);
		*(.rodata);
		*(.rodata.*);
		_end_text = . ;

		/* Imagebld adds the compressed image here. The link fails if there isn't enough space before it. */
		. = 0x3000;
		kernel = . ;
	}
		/* ram allocations */

	.data ( HEADER + SIZEOF(.text) ) : AT ( HEADER_LOAD + SIZEOF(.text) ) {
		_start_data = .;
		*(.data);
		*(.sdata);
		*(.sdata2);
		*(.got);
		*(.*);
		_end_data = .;
		}

/* the data (initialized globals) is moved to ram by the startup code */
	_start_load_data = LOADADDR(.data);
	_end_load_data = LOADADDR(.data) + SIZEOF(.data);

	.bss ( ADDR(.data) + SIZEOF(.data) ) : {
		_bss = .;
		*(.bss)
		*(.sbss)
		*(COMMON)
		_ebss = . ;
		_heap = . ;
	}

	/* They would be where the compressed image goes */
	ASSERT (SIZEOF(.data) == 0 && SIZEOF(.bss) == 0, "The XBE loader can't have variables outside of .text")
}
