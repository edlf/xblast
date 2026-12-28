/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#ifndef MENU_MISC_DUMPFILE_H_
#define MENU_MISC_DUMPFILE_H_

#include <stdint.h>

// Save data as \XBlast\<folder>\<name>_<number>.bin and show the result. Existing files are never replaced.
// It goes to E:, or to the drive that the user selects if there are USB drives. data must stay valid until it returns.
void saveDump(char *folder, const char *name, const uint8_t *data, const uint32_t size);

#endif /* MENU_MISC_DUMPFILE_H_ */
