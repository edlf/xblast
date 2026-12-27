#ifndef memory_layout_h
#define memory_layout_h

/* a retail Xbox has 64 MB of RAM */
#define RAMSIZE (64 * 1024*1024)
/* place GDT at 0xA0000 */
#define GDT_LOC 0xA0000
/* place IDT at 0xB0000 */
#define IDT_LOC 0xB0000
/* the protected mode part of the kernel has to reside at 1 MB in RAM */
#define KERNEL_PM_CODE     0x00100000
/* 8 MB ought to be enough kernel */
#define KERNEL_PM_CODE_END 0x00900000

#define INITRD_START       KERNEL_PM_CODE_END
#define MAX_INITRD_END     0x01A00000

#define MEMORYMANAGERSTART MAX_INITRD_END
#define MEMORYMANAGEREND   0x02FFFFFF

#define CODE_LOC_START 0x03800000 /* Decompressed cromwell binary get puts at that offset in RAM */

#define STACK_TOP CODE_LOC_START /* Stack is going down on x86 */

#define MEMORYMANAGERSIZE  (MEMORYMANAGEREND - MEMORYMANAGERSTART)

/* the size of the framebuffer (defaults to 4 MB) */
#define FB_SIZE 0x00400000
/* the start of the framebuffer */
#define FB_START (0xf0000000 | (RAMSIZE - FB_SIZE))

#define LPCFlashadress 0xFF000000u

#endif /* #ifndef memory_layout_h */
