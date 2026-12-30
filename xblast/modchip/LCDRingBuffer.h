// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * LCDRingBuffer.h
 *
 *  Created on: Feb 8, 2017
 *      Author: cromwelldev
 */

#ifndef LIB_LPCMOD_LCDRINGBUFFER_H_
#define LIB_LPCMOD_LCDRINGBUFFER_H_

#include <stdbool.h>
#include <stdint.h>

// The display gets these later, from runBackgroundTasks(). They are lost when there are already too many.
// delay: how long the display needs for it, in us.
void putInLCDRingBuffer(uint8_t data, bool isText, uint16_t delay);

void LCDRingBufferInit(void);
void updateLCDRingBuffer(void); // Does one step, if the display is ready
bool isLCDRingBufferBusy(void); // If there is something left to send

#endif /* LIB_LPCMOD_LCDRINGBUFFER_H_ */
