// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef MENU_MISC_DUMPFILE_H_
#define MENU_MISC_DUMPFILE_H_

#include <stdint.h>

// Ask for a drive and a folder, save data there as <name>_<number>.bin and show the result. Existing files are never
// replaced. \XBlast\<folder> is suggested, and created if needed. data must stay valid until it returns.
void saveDump(const char* folder, const char* name, const uint8_t* data, const uint32_t size);

#endif /* MENU_MISC_DUMPFILE_H_ */
