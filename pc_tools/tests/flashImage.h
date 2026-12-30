// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef TESTS_FLASHIMAGE_H_
#define TESTS_FLASHIMAGE_H_

#include "FlashDriver.h"
#include <stdint.h>

// What the tests of the modchips flash. Can be changed after makeOSImage().
extern uint8_t  image[1024 * 1024];

// A valid XBlast OS image of 256KB, as pc_tools/imagebld does. The rest is empty.
void            makeOSImage(void);

// Runs what was started until it's done, and returns why it failed
FlashErrorcodes finishFlash(void);

#endif /* TESTS_FLASHIMAGE_H_ */
