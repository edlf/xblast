// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef SIMULATOR_HARDWARE_H_
#define SIMULATOR_HARDWARE_H_

// The makefile includes this before everything else in all the files of the firmware. It replaces what a normal program
// isn't allowed to do. The code of the firmware doesn't change.

#include "drivers/cpu/cpu.h"
#include "include/ioports.h"
#include "include/memory_layout.h"
#include "pc.h"

uint8_t  inputByte(uint16_t port);
uint16_t inputWord(uint16_t port);
uint32_t inputDword(uint16_t port);
void     outputByte(uint16_t port, uint8_t value);
void     outputWord(uint16_t port, uint16_t value);
void     outputDword(uint16_t port, uint32_t value);

#define IoInputByte   inputByte
#define IoInputWord   inputWord
#define IoInputDword  inputDword
#define IoOutputByte  outputByte
#define IoOutputWord  outputWord
#define IoOutputDword outputDword

#define enableInterrupts()
#define disableInterrupts()      0
#define restoreInterrupts(flags) ((void)(flags))

// The picture goes straight to the window
#undef FB_START
#define FB_START ((uint32_t)shared->picture)
#undef SCREEN_SAVER_START
#define SCREEN_SAVER_START ((uint32_t)shared->screenSaver)

#endif /* SIMULATOR_HARDWARE_H_ */
