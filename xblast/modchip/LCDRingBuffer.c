// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * LCDRingBuffer.c
 *
 *  Created on: Feb 8, 2017
 *      Author: cromwelldev
 */

#include "LCDRingBuffer.h"
#include "lib/time/timeManagement.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/modchip/BootLPCMod.h"

// XBlast and SmartXX: everything is in LCD_DATA
#define DISPLAY_RS 0x02 // Text, instead of a command
// Xecuter 3: X3_DISP_O_CMD has these, X3_DISP_O_DAT the data
#define X3_DISPLAY_RS 0x01
// Same for all of them. The display reads the data when it goes back to 0.
#define DISPLAY_E 0x04

#define MAX_OPERATIONS 256

typedef struct {
    uint8_t  data;
    bool     isText;
    uint16_t delayInUs;
} Operation;

typedef enum {
    Step_NextOperation,
    Step_WriteHighNibble,
    Step_WriteLowNibble
} Step;

static Operation operations[MAX_OPERATIONS];
static uint32_t  firstOperation;
static uint32_t  operationCount;

static Operation currentOperation;
static Step      step;
static uint32_t  lastWriteTime; // In us

void             LCDRingBufferInit(void) {
    firstOperation             = 0;
    operationCount             = 0;
    step                       = Step_NextOperation;
    lastWriteTime              = 0;
    currentOperation.delayInUs = 0;
}

void putInLCDRingBuffer(uint8_t data, bool isText, uint16_t delay) {
    if (operationCount == MAX_OPERATIONS) {
        debugSPIPrint(DEBUG_MISC, "LCD RingBuf overflow.\n");
        return;
    }
    operations[(firstOperation + operationCount) % MAX_OPERATIONS] = (Operation){data, isText, delay};
    operationCount++;
}

// These displays get 4 bits at a time
static void writeNibble(uint8_t nibble, bool isText) {
    if (isXecuter3()) {
        const uint8_t command = isText ? X3_DISPLAY_RS : 0;

        WriteToIO(X3_DISP_O_DAT, nibble << 4);
        WriteToIO(X3_DISP_O_CMD, command);
        WriteToIO(X3_DISP_O_CMD, command | DISPLAY_E);
        WriteToIO(X3_DISP_O_CMD, command);
    } else {
        // Bits 6 to 3 are bits 2, 3, 0 and 1 of the nibble
        const uint8_t value = ((nibble << 4) & 0x50) | ((nibble << 2) & 0x28) | (isText ? DISPLAY_RS : 0);

        WriteToIO(LCD_DATA, value);
        WriteToIO(LCD_DATA, value | DISPLAY_E);
        WriteToIO(LCD_DATA, value);
    }
    lastWriteTime = getTimerTicks();
}

void updateLCDRingBuffer(void) {
    if (getTimerTicks() - lastWriteTime < getTicksForUS(currentOperation.delayInUs)) {
        return;
    }

    switch (step) {
    case Step_NextOperation:
        if (operationCount > 0) {
            currentOperation = operations[firstOperation];
            firstOperation   = (firstOperation + 1) % MAX_OPERATIONS;
            operationCount--;
            step = Step_WriteHighNibble;
        }
        break;
    case Step_WriteHighNibble:
        writeNibble(currentOperation.data >> 4, currentOperation.isText);
        step = Step_WriteLowNibble;
        break;
    case Step_WriteLowNibble:
        writeNibble(currentOperation.data & 0x0F, currentOperation.isText);
        step = Step_NextOperation;
        break;
    }
}
