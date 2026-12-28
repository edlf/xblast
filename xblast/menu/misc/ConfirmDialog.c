/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#include "ConfirmDialog.h"
#include "BootVideo.h"
#include "drivers/usb/sys/xpad.h"
#include "lib/cromwell/cromString.h"
#include "lib/cromwell/cromSystem.h"
#include "string.h"
#include "video.h"
#include "xblast/modchip/xblastDebug.h"

char lastConfirmedQuestion[100];

bool ConfirmDialog(char* question) {
    uint32_t yPos        = 120;
    bool     isConfirmed = false;

    BootVideoClearScreen(&jpegBackdrop, 0, 0xffff);
    VIDEO_ATTR = 0xffff1515; // Red characters.
    yPos       = centerScreenPrintk(yPos, "\2%s\n", question);
    VIDEO_ATTR = 0x00ffffff; // Back to white
    yPos       = centerScreenPrintk(yPos, "Hold Start to confirm (keyboard: F1, remote: Play)\n");
    centerScreenPrintk(yPos, "Press Back to cancel (keyboard: Esc)");

    while (cromwellLoop()) {
        if (risefall_xpad_STATE(XPAD_STATE_START)) {
            debugSPIPrint(DEBUG_GENERAL_UI, "All correct buttons pressed. Accepting.\n");
            isConfirmed = true;
            break;
        }

        if (risefall_xpad_STATE(XPAD_STATE_BACK) == 1) {
            break;
        }
    }
    BootVideoClearScreen(&jpegBackdrop, 0, 0xffff);

    return isConfirmed;
}

bool ConfirmDialogOnce(char* question) {
    if (strncmp(question, lastConfirmedQuestion, sizeof(lastConfirmedQuestion) - 1) == 0) {
        return true;
    }

    if (ConfirmDialog(question)) {
        strncpy(lastConfirmedQuestion, question, sizeof(lastConfirmedQuestion) - 1);
        return true;
    }
    return false;
}
