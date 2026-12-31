// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef DRIVERS_VIDEO_SCREENSAVER_H_
#define DRIVERS_VIDEO_SCREENSAVER_H_

#include <stdbool.h>

// Shows moving stars after 5 minutes without input. The first press only brings it back, the menus don't get it.
// Can be turned off in the system settings.
// runBackgroundTasks() calls this all the time.
void updateScreenSaver(void);

// The normal picture, for another 5 minutes. For work that goes on without input, and before XBlast OS is left.
void keepScreenOn(void);

bool isScreenSaverShown(void);

#endif /* DRIVERS_VIDEO_SCREENSAVER_H_ */
