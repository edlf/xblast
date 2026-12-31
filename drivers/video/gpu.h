// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef GPU_H
#define GPU_H

#ifndef __ASSEMBLER__
#include <stdint.h>
#endif

// The GPU registers are in memory. These are the parts we use, at their offset from GPU_BASE.
#define GPU_BASE    0xFD000000
#define GPU_PMC     0x000000 // Master control
#define GPU_PBUS    0x001000 // Bus interface. The X-codes set many of its registers, most of them are for the RAM.
#define GPU_PVIDEO  0x008000 // Overlay
#define GPU_PVIO    0x0C0000 // VGA registers: sequencer and graphics controller
#define GPU_PFB     0x100000 // Memory controller
#define GPU_PEXTDEV 0x101000 // What is connected to the chip
#define GPU_PCRTC   0x600000 // What part of the memory is shown
#define GPU_PCIO    0x601000 // VGA registers: CRTC and attribute controller
#define GPU_PRAMDAC 0x680000 // Timing and format of the output
#define GPU_PRMDIO  0x681000 // VGA registers: palette

// NVIDIA never documented the registers. What they do is known from other projects: the Linux driver (nouveau,
// dispnv04/nvreg.h), where most of them have shorter names, envytools, xemu (hw/xbox/nv2a/nv2a_regs.h) and the specifications
// of OXOS. A register that is only a number in our code has no name there either.

// In GPU_PMC and GPU_PCRTC, at the same place
#define GPU_INTERRUPT_STATUS 0x100 // Writing 1 clears it
#define GPU_INTERRUPT_ENABLE 0x140

#define PMC_VERSION (GPU_PMC + 0x000) // The lowest byte is the revision

// Settings of the connection to the RAM, from OXOS: 0 is 0x0B0, 14 is 0x0E8. What each one is for isn't known. With wrong values in
// 0 or 3 the dashboard is drawn garbled, and 2 depends on the type of RAM chips.
#define PBUS_RAM_INTERFACE(number) (GPU_PBUS + 0x0B0 + (number) * 4)

// Timing of the DQS signal of the RAM. The name is ours, from what our X-codes use it for. Only this bit is known.
#define PBUS_RAM_DQS       (GPU_PBUS + 0x210)
#define PBUS_RAM_DQS_EARLY 0x100 // Chips of 256Mbit need it, the original ones aren't stable with it

// How the pins to the RAM are set up, from OXOS. What each one is for isn't known. The Linux driver also reads the first
// 8 on newer GPUs, as 2 groups of 4. The retail 2BL doesn't change the last two.
#define PBUS_RAM_PADS_FIRST   (GPU_PBUS + 0x214)
#define PBUS_RAM_PADS(number) (GPU_PBUS + 0x22C + (number) * 4) // 0 to 9
// To measure them, the retail 2BL uses the result to calculate the settings
#define PBUS_RAM_PADS_MEASURE (GPU_PBUS + 0x220)
#define PBUS_RAM_PADS_SELECT  (GPU_PBUS + 0x228)

#define PFB_CONFIG_0        (GPU_PFB + 0x200) // Enables the second rank
#define PFB_CONFIG_1        (GPU_PFB + 0x204) // How the RAM is addressed: number of column bits...
#define PFB_REFRESH_CONTROL (GPU_PFB + 0x210) // The highest bit turns on the automatic refresh
// Not confirmed: OXOS lists it with the refresh and timing, and it's one of the RAM timings on newer GPUs (envytools)
#define PFB_RAM_TIMING (GPU_PFB + 0x228)
// The mode registers of the RAM chips, the rank is 0 or 1. The Linux driver uses the same ones on newer GPUs.
#define PFB_RAM_MODE(rank)          (GPU_PFB + 0x2C0 + (rank) * 8)
#define PFB_RAM_EXTENDED_MODE(rank) (GPU_PFB + 0x2C4 + (rank) * 8)
#define PFB_REFRESH                 (GPU_PFB + 0x2D0) // Writing 1 does it once
#define PFB_PRECHARGE               (GPU_PFB + 0x2D4) // Same
// Setup of the RAM controller, from OXOS: 0 is 0x328, 4 is 0x338. What each one is for isn't known.
#define PFB_RAM_CONTROLLER(number) (GPU_PFB + 0x328 + (number) * 4)
#define PFB_WBC                    (GPU_PFB + 0x410) // The name is from xemu, where bit 16 is a flush

#define PEXTDEV_STRAPS (GPU_PEXTDEV + 0x000) // Settings from resistors on the board. The highest bit replaces them with the written ones.

#define PCRTC_START (GPU_PCRTC + 0x800) // Address of the picture

#define PRAMDAC_CORE_PLL   (GPU_PRAMDAC + 0x500) // Clock of the GPU
#define PRAMDAC_PLL_SELECT (GPU_PRAMDAC + 0x50C) // Which clocks use a PLL that is set by software

// How pixels become colors. What each bit does isn't documented, but with this value they go through the palette: the
// retail kernel sets it for 32 bits per pixel (OXOS, Cxbx-Reloaded), and nxdk loads its gamma ramp in the palette then.
#define PRAMDAC_GENERAL_CONTROL (GPU_PRAMDAC + 0x600)
#define GENERAL_CONTROL_32BPP   0x00100030

#define PRAMDAC_COLOR_FORMAT (GPU_PRAMDAC + 0x630)
#define PRAMDAC_MARGIN_COLOR (GPU_PRAMDAC + 0x84C) // Outside of the picture
#define PRAMDAC_DEBUG_0      (GPU_PRAMDAC + 0x880) // This one and the next can scale the picture
#define PRAMDAC_DEBUG_1      (GPU_PRAMDAC + 0x884)
#define PRAMDAC_DEBUG_2      (GPU_PRAMDAC + 0x888)
#define PRAMDAC_DEBUG_3      (GPU_PRAMDAC + 0x88C)
// The name is ours: it's always set to black in the format of the output, like the margin. In YUV with bit 30, that is unknown.
#define PRAMDAC_BLACK_COLOR (GPU_PRAMDAC + 0x8C4)
// Size of the source divided by the size on the screen, 0x10000000 is 1. Worked out from the values in the specifications of OXOS.
#define PRAMDAC_SCALE_HORIZONTAL (GPU_PRAMDAC + 0x898)
#define PRAMDAC_SCALE_VERTICAL   (GPU_PRAMDAC + 0x89C)

#define COLOR_FORMAT_RGB    0
#define COLOR_FORMAT_YUV    2
#define COLOR_FORMAT_YUV_HD 3

// Standard VGA. These have registers of their own: one address is for the number of the register, one for its value.
#define VGA_ATTRIBUTE       (GPU_PCIO + 0x3C0) // Both at the same address, first the number
#define VGA_CRTC_INDEX      (GPU_PCIO + 0x3D4)
#define VGA_CRTC_VALUE      (GPU_PCIO + 0x3D5)
#define VGA_STATUS          (GPU_PCIO + 0x3DA) // After reading it, VGA_ATTRIBUTE expects a number
#define VGA_SEQUENCER_INDEX (GPU_PVIO + 0x3C4)
#define VGA_SEQUENCER_VALUE (GPU_PVIO + 0x3C5)
#define VGA_GRAPHICS_INDEX  (GPU_PVIO + 0x3CE)
#define VGA_GRAPHICS_VALUE  (GPU_PVIO + 0x3CF)
#define VGA_PALETTE_MASK    (GPU_PRMDIO + 0x3C6)
#define VGA_PALETTE_INDEX   (GPU_PRMDIO + 0x3C8) // Of the first level that is written
#define VGA_PALETTE_VALUE   (GPU_PRMDIO + 0x3C9) // Red, green and blue, then the ones of the next level

// Registers of the CRTC. They have 8 bits, the other bits of bigger values are in the ones called HIGH_BITS.
#define CRTC_HORIZONTAL_TOTAL       0x00
#define CRTC_HORIZONTAL_DISPLAY_END 0x01
#define CRTC_HORIZONTAL_BLANK_START 0x02
#define CRTC_HORIZONTAL_BLANK_END   0x03
#define CRTC_HORIZONTAL_SYNC_START  0x04
#define CRTC_HORIZONTAL_SYNC_END    0x05 // And bit 5 of CRTC_HORIZONTAL_BLANK_END
#define CRTC_VERTICAL_TOTAL         0x06
#define CRTC_VERTICAL_HIGH_BITS     0x07 // Bits 8 and 9
#define CRTC_CELL_HEIGHT            0x09 // And two more of these bits
#define CRTC_VERTICAL_SYNC_START    0x10
#define CRTC_VERTICAL_DISPLAY_END   0x12
#define CRTC_LINE_LENGTH            0x13 // In the memory
#define CRTC_UNDERLINE              0x14
#define CRTC_VERTICAL_BLANK_START   0x15
#define CRTC_VERTICAL_BLANK_END     0x16
#define CRTC_MODE                   0x17
#define CRTC_LINE_COMPARE           0x18 // For a split screen

// Only on NVIDIA chips
#define CRTC_REPAINT_0            0x19 // And bits 8 to 10 of CRTC_LINE_LENGTH
#define CRTC_REPAINT_1            0x1A
#define CRTC_FIFO                 0x1B
#define CRTC_LOCK                 0x1F
#define CRTC_FIFO_LOW_LIMIT       0x20
#define CRTC_MEMORY_LATCH         0x22
#define CRTC_HIGHEST_BITS         0x25 // Of both directions
#define CRTC_PIXEL_FORMAT         0x28
#define CRTC_HORIZONTAL_HIGH_BITS 0x2D // Bit 8
#define CRTC_LCD                  0x33
#define CRTC_INTERLACE            0x39
#define CRTC_HEAD                 0x44

#define CRTC_MODE_SYNC_ON 0x80
#define CRTC_LOCK_OPEN    0x57 // Allows changing the registers that aren't standard VGA

#ifndef __ASSEMBLER__

static inline void gpuWrite(uint32_t offset, uint32_t value) {
    *(volatile uint32_t*)(GPU_BASE + offset) = value;
}

static inline void gpuWrite8(uint32_t offset, uint8_t value) {
    *(volatile uint8_t*)(GPU_BASE + offset) = value;
}

static inline uint32_t gpuRead(uint32_t offset) {
    return *(volatile uint32_t*)(GPU_BASE + offset);
}

static inline uint8_t gpuRead8(uint32_t offset) {
    return *(volatile uint8_t*)(GPU_BASE + offset);
}

static inline void crtcWrite(uint8_t index, uint8_t value) {
    gpuWrite8(VGA_CRTC_INDEX, index);
    gpuWrite8(VGA_CRTC_VALUE, value);
}

static inline uint8_t crtcRead(uint8_t index) {
    gpuWrite8(VGA_CRTC_INDEX, index);
    return gpuRead8(VGA_CRTC_VALUE);
}

#endif // __ASSEMBLER__

#endif
