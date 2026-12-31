// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef OSIMAGE_H_
#define OSIMAGE_H_

#include "BiosIdentifier.h"
#include "FlashHelpers.h"
#include <stdbool.h>

// XBlast OS as it's in the flash. A BiosIdentifier is at the very end, and the settings are after the BIOS.
#define OS_IMAGE_SIZE (256 * 1024)

// If this is the end of an image of XBlast OS, any version
bool            OSImage_isXBlastOS(const struct BiosIdentifier* id);

// Before an update
FlashErrorcodes OSImage_check(const uint8_t* image, uint32_t size);

// Where the settings are in the image, or 0 if it has none or isn't XBlast OS
uint32_t        OSImage_getSettingsOffset(const struct BiosIdentifier* id);

#endif /* OSIMAGE_H_ */
