// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef memory_layout_h
#define memory_layout_h

/* a retail Xbox has 64 MB of RAM */
#define RAMSIZE (64 * 1024 * 1024)
/* place GDT at 0xA0000 */
#define GDT_LOC 0xA0000
/* place IDT at 0xB0000 */
#define IDT_LOC 0xB0000
/* only the screen saver uses the RAM between these, see docs/Memorymap.txt */
#define FREE_RAM_START 0x00100000
#define FREE_RAM_END   0x01A00000

/* the heap, for malloc() */
#define MEMORYMANAGERSTART FREE_RAM_END
#define MEMORYMANAGERSIZE  (22 * 1024 * 1024)

#define CODE_LOC_START 0x03800000 /* XBlast OS is unpacked here */

#define STACK_TOP CODE_LOC_START /* Stack is going down on x86 */

/* the size of the framebuffer (defaults to 4 MB) */
#define FB_SIZE 0x00400000
/* the start of the framebuffer */
#define FB_START (0xf0000000 | (RAMSIZE - FB_SIZE))
/* the picture of the screen saver, same size. The full RAM test overwrites it, but only after a button was pressed */
#define SCREEN_SAVER_START (0xf0000000 | FREE_RAM_START)

#define LPC_FLASH_ADDRESS 0xFF000000u

#endif /* #ifndef memory_layout_h */
