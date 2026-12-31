// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * backgroundTasks.h
 *
 *  Created on: Jan 30, 2017
 *      Author: cromwelldev
 */

#ifndef LIB_MISC_BACKGROUND_TASKS_H_
#define LIB_MISC_BACKGROUND_TASKS_H_

// Keeps USB, the network, the LCD and the power button working. Everything that waits has to call it all the time.
// In a thread, it lets the main loop go on instead. See threads.h.
void runBackgroundTasks(void);

#endif /* LIB_MISC_BACKGROUND_TASKS_H_ */
