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

// The CRTC registers share two addresses: one for the number of the register, one for its value

static inline void crtcWrite(uint8_t index, uint8_t value) {
    gpuWrite8(GPU_PCIO + 0x3D4, index);
    gpuWrite8(GPU_PCIO + 0x3D5, value);
}

static inline uint8_t crtcRead(uint8_t index) {
    gpuWrite8(GPU_PCIO + 0x3D4, index);
    return gpuRead8(GPU_PCIO + 0x3D5);
}

#endif
