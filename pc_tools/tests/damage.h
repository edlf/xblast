// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef TESTS_DAMAGE_H_
#define TESTS_DAMAGE_H_

#include <stdint.h>

// The same number gives the same damage again
void     startRandom(uint32_t number);
uint32_t pickRandom(uint32_t limit); // Always below the limit
uint32_t pickRandomValue(void);      // Mostly the ones that are likely to cause trouble

// Changes, removes and adds a few things. Returns the new size, at most maxSize.
uint32_t damageText(char* text, uint32_t size, uint32_t maxSize);

#endif /* TESTS_DAMAGE_H_ */
