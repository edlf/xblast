// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * timeManagement.h
 *
 *  Created on: Aug 7, 2016
 *      Author: bennyboy
 *
 *  The Xbox has the same two timers as a PC, but both run about 6% slower:
 *
 *  - PIT, 1.125MHz (1.193182MHz on a PC). setupTimers() makes it raise an
 *    interrupt every ms, which BIOS_TICK_COUNT counts.
 *  - ACPI timer, 3.375MHz (3.579545MHz on a PC). A 32-bit counter that starts
 *    again from 0 after 21 minutes. It also works without interrupts.
 */

#ifndef LIB_TIME_TIMEMANAGEMENT_H_
#define LIB_TIME_TIMEMANAGEMENT_H_

#include <stdint.h>

#define PIT_TICKS_PER_MS   1125
#define TIMER_PORT         0x8008 // The ACPI timer
#define TIMER_TICKS_PER_MS 3375

// These also work without interrupts, but nothing else runs in the meantime
void     wait_ms_blocking(uint32_t ms); // Up to 20 minutes
void     wait_us_blocking(uint32_t us); // Up to a second

// The menus, USB and the network keep working in the meantime
void     wait_ms(uint32_t ms);

uint32_t getMS(void); // Since XBlast OS was started
uint32_t getElapsedTimeSince(uint32_t startValue_ms);

// For short times. Subtract two of them, that's also right when the timer starts again from 0.
uint32_t getTimerTicks(void);
uint32_t getTicksForUS(uint32_t us); // Up to a second

#endif /* LIB_TIME_TIMEMANAGEMENT_H_ */
