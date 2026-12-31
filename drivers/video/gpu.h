// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef GPU_H
#define GPU_H

#include <stdint.h>

// The GPU registers are in memory. These are the parts we use, at their offset from GPU_BASE.
#define GPU_BASE    0xFD000000
#define GPU_PMC     0x000000 // Master control
#define GPU_PVIO    0x0C0000 // VGA registers: sequencer and graphics controller
#define GPU_PCRTC   0x600000 // What part of the memory is shown
#define GPU_PCIO    0x601000 // VGA registers: CRTC and attribute controller
#define GPU_PRAMDAC 0x680000 // Timing and format of the output

// NVIDIA never documented the registers. What they do is known from the Linux driver (nouveau, dispnv04/nvreg.h), where
// most of them have shorter names. A register that is only a number in our code has no name there either.

// In GPU_PMC and GPU_PCRTC, at the same place
#define GPU_INTERRUPT_STATUS 0x100 // Writing 1 clears it
#define GPU_INTERRUPT_ENABLE 0x140

#define PCRTC_START (GPU_PCRTC + 0x800) // Address of the picture

#define PRAMDAC_COLOR_FORMAT (GPU_PRAMDAC + 0x630)
#define PRAMDAC_MARGIN_COLOR (GPU_PRAMDAC + 0x84C) // Outside of the picture
#define PRAMDAC_DEBUG_0      (GPU_PRAMDAC + 0x880) // This one and the next can scale the picture
#define PRAMDAC_DEBUG_1      (GPU_PRAMDAC + 0x884)
#define PRAMDAC_DEBUG_2      (GPU_PRAMDAC + 0x888)
#define PRAMDAC_DEBUG_3      (GPU_PRAMDAC + 0x88C)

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
#define CRTC_HIGHEST_BITS         0x25 // Of both directions
#define CRTC_PIXEL_FORMAT         0x28
#define CRTC_HORIZONTAL_HIGH_BITS 0x2D // Bit 8
#define CRTC_LCD                  0x33
#define CRTC_INTERLACE            0x39
#define CRTC_HEAD                 0x44

#define CRTC_MODE_SYNC_ON 0x80
#define CRTC_LOCK_OPEN    0x57 // Allows changing the registers that aren't standard VGA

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

#endif
