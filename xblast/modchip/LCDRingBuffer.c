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

#define DISPLAY_E 0x04

typedef struct
{
    uint8_t  dataToWrite;
    uint8_t  rsFlag;
    uint16_t delayInUs;
} DataOperation_t;

typedef enum {
    InternalOp_ReadyForNewOp,
    InternalOp_WriteHighNibble,
    InternalOp_WriteLowNibble
} InternalOp;

#define _ringBufSize 1024
static const uint16_t  ringBufSize = _ringBufSize;
static uint8_t         ringBuf[_ringBufSize];
static uint16_t        inPos      = 0;
static uint16_t        outPos     = 0;
static bool            rollOver   = false;
static InternalOp      internalOp = InternalOp_ReadyForNewOp;
static DataOperation_t currentOp;
static uint32_t        systickStartValue = 0;

static void            putInBuf(DataOperation_t* input);
static void            getFromBuf(DataOperation_t* output);
static void            xecuter3LCDWrite(uint8_t data, uint8_t RSFlag);
static void            smartXXLCDwrite(uint8_t data);

void                   putInLCDRingBuffer(uint8_t data, uint8_t RS, uint16_t delay) {
    DataOperation_t operation;
    operation.dataToWrite = data;
    operation.rsFlag      = RS;
    operation.delayInUs   = delay;

    putInBuf(&operation);
}

void LCDRingBufferInit(void) {
    inPos               = 0;
    outPos              = 0;
    rollOver            = false;
    internalOp          = InternalOp_ReadyForNewOp;
    systickStartValue   = 0;
    currentOp.delayInUs = 0;
}

void updateLCDRingBuffer(void) {
    if (getElapseMicroSecondsSince(systickStartValue) >= currentOp.delayInUs) {
        switch (internalOp) {
        default:
        case InternalOp_ReadyForNewOp:
            if (outPos != inPos || rollOver) {
                getFromBuf(&currentOp);
                internalOp = InternalOp_WriteHighNibble;
            }
            // Do nothing
            break;
        case InternalOp_WriteHighNibble:
            if (isXecuter3()) {
                xecuter3LCDWrite(currentOp.dataToWrite & 0xF0, currentOp.rsFlag);
            } else {
                // Maps     0,b6,b7,b4,b5,E,RS,0
                uint8_t highNibble = ((currentOp.dataToWrite >> 2) & 0x28) | currentOp.rsFlag;
                highNibble |= (currentOp.dataToWrite >> 0) & 0x50;
                smartXXLCDwrite(highNibble);
            }

            systickStartValue = getUS();
            internalOp        = InternalOp_WriteLowNibble;
            break;
        case InternalOp_WriteLowNibble:
            if (isXecuter3()) {
                xecuter3LCDWrite(currentOp.dataToWrite << 4, currentOp.rsFlag);
            } else {
                // Maps     0,b2,b3,b0,b1,E,RS,0
                uint8_t lowNibble = ((currentOp.dataToWrite << 2) & 0x28) | currentOp.rsFlag;
                lowNibble |= (currentOp.dataToWrite << 4) & 0x50;
                smartXXLCDwrite(lowNibble);
            }

            systickStartValue = getUS();
            internalOp        = InternalOp_ReadyForNewOp;
            break;
        }
    }
}

static void putInBuf(DataOperation_t* input) {
    uint8_t*       data = (uint8_t*)input;
    uint8_t        i;

    const uint16_t projectedEnd = inPos + sizeof(DataOperation_t);

    // Drop if no space left.
    if ((rollOver && (projectedEnd > outPos)) ||
        (rollOver == false && (projectedEnd % ringBufSize) < projectedEnd && (projectedEnd % ringBufSize) > outPos)) {
        debugSPIPrint(DEBUG_MISC, "LCD RingBuf overflow. inPos=%u  outPos=%u    rollOver=%u\n", inPos, outPos, rollOver);
        return;
    }

    for (i = 0; i < sizeof(DataOperation_t); i++) {
        ringBuf[inPos] = data[i];
        inPos++;
        if (inPos >= ringBufSize) {
            inPos    = 0;
            rollOver = true;
        }
    }
}

static void getFromBuf(DataOperation_t* output) {
    uint8_t* ptr = (uint8_t*)output;
    uint8_t  i;

    for (i = 0; i < sizeof(DataOperation_t); i++) {
        ptr[i] = ringBuf[outPos];
        outPos++;
        if (outPos >= ringBufSize) {
            outPos   = 0;
            rollOver = false;
        }
    }
}

static void xecuter3LCDWrite(uint8_t data, uint8_t RSFlag) {
    WriteToIO(X3_DISP_O_DAT, data); // Place b6,b7,b4,b5,x,x,x,x
    WriteToIO(X3_DISP_O_CMD, RSFlag);
    // Raise E signal line
    // 2
    WriteToIO(X3_DISP_O_CMD, RSFlag | DISPLAY_E);
    // Drop E signal line
    // 3
    WriteToIO(X3_DISP_O_CMD, RSFlag);
}

static void smartXXLCDwrite(uint8_t data) {
    WriteToIO(LCD_DATA, data); // Place bit7,bit6,bit5,bit4,E,RS,x
    data |= DISPLAY_E;
    // Raise E signal line
    WriteToIO(LCD_DATA, data); // Place bit7,bit6,bit5,bit4,E,RS,x
    data ^= DISPLAY_E;
    // Drop E signal line
    WriteToIO(LCD_DATA, data); // Place bit7,bit6,bit5,bit4,E,RS,x
}
