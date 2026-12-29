// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef _WEBUPLOAD_H_
#define _WEBUPLOAD_H_

#include <stdbool.h>

// Forgets the last upload
void webUploadReset(void);
// A file was received and the browser got the answer
bool webUploadIsOver(void);

#endif
