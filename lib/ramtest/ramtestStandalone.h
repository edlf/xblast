/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

// Interface between XBlast OS and the standalone RAM tester embedded in it

#ifndef _RAMTESTSTANDALONE_H_
#define _RAMTESTSTANDALONE_H_

#define RAMTEST_BLOCK_SIZE 0x10000 // Everything the standalone tester needs: code, data and stack

#ifndef __ASSEMBLER__

#include <stdint.h>

// Only 32 bit fields, both sides are built with different packing options
typedef struct {
    uint32_t ramSize;    // In bytes
    uint32_t otherBlock; // Known good block the tester can move to
    // Framebuffer as it is set up right now, 32 bits per pixel. Nothing here is assumed from the video mode.
    uint32_t fbPixels; // Where to draw
    uint32_t fbWidth;
    uint32_t fbHeight;
    uint32_t fbStride; // Bytes per line
    uint32_t fbMarginX;
    uint32_t fbMarginY;
    uint32_t fbStart; // RAM it takes up, tested last
    uint32_t fbEnd;
} RamTestParams;

// Copy to the start of a zeroed block and jump there with interrupts off and eax pointing to a RamTestParams
extern const unsigned char ramtestStandaloneStart[];
extern const unsigned char ramtestStandaloneEnd[];

#endif // __ASSEMBLER__

#endif // _RAMTESTSTANDALONE_H_
