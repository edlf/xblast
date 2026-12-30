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
#include "xblast/modchip/ModchipControl.h"
#include "xblast/modchip/ModxoLCD.h"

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

static Operation operations[MAX_OPERATIONS];
static uint32_t  firstOperation;
static uint32_t  operationCount;

static Operation currentOperation;
static int       writesDone; // Of the current operation
static int       writeCount;

static uint32_t  lastWriteTime; // In ticks
static uint32_t  waitTime;      // After it, in us

// What was already sent still needs its time
void             LCDRingBufferInit(void) {
    firstOperation = 0;
    operationCount = 0;
    writesDone     = 0;
    writeCount     = 0;
}

bool isLCDRingBufferBusy(void) {
    return operationCount > 0 || writesDone < writeCount;
}

void putInLCDRingBuffer(uint8_t data, bool isText, uint16_t delay) {
    if (operationCount == MAX_OPERATIONS) {
        debugSPIPrint(DEBUG_MISC, "LCD RingBuf overflow.\n");
        return;
    }
    operations[(firstOperation + operationCount) % MAX_OPERATIONS] = (Operation){data, isText, delay};
    operationCount++;
}

// These displays get 4 bits at a time. The ones of a Modxo are in ModxoLCD.c.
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
}

static void startNextOperation(void) {
    currentOperation = operations[firstOperation];
    firstOperation   = (firstOperation + 1) % MAX_OPERATIONS;
    operationCount--;

    writesDone = 0;
    writeCount = isModxo() ? ModxoLCD_getWriteCount() : 2;
}

static void doNextWrite(void) {
    const uint8_t data   = currentOperation.data;
    const bool    isText = currentOperation.isText;

    if (isModxo()) {
        waitTime = MODXO_LCD_WRITE_TIME;
        if (ModxoLCD_write(data, isText, writesDone)) {
            waitTime += currentOperation.delayInUs;
        }
    } else {
        writeNibble(writesDone == 0 ? data >> 4 : data & 0x0F, isText);
        waitTime = currentOperation.delayInUs;
    }
    lastWriteTime = getTimerTicks();
    writesDone++;
}

void updateLCDRingBuffer(void) {
    if (isLCDRingBufferBusy() == false || getTimerTicks() - lastWriteTime < getTicksForUS(waitTime)) {
        return;
    }

    if (writesDone < writeCount) {
        doNextWrite();
    } else {
        startNextOperation();
    }
}
