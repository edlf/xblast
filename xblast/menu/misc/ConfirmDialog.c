// SPDX-License-Identifier: GPL-2.0-or-later

#include "ConfirmDialog.h"
#include "BootVideo.h"
#include "drivers/usb/sys/xpad.h"
#include "lib/misc/backgroundTasks.h"
#include "lib/misc/print.h"
#include "string.h"
#include "video.h"
#include "xblast/modchip/xblastDebug.h"

char lastConfirmedQuestion[100];

bool ConfirmDialog(const char* question) {
    uint32_t yPos        = 120;
    bool     isConfirmed = false;

    BootVideoClearScreen(0, 0xffff);
    textColor = getTheme()->bad;
    yPos      = centerScreenPrintk(yPos, "\2%s\n", question);
    textColor = getTheme()->text;
    yPos      = centerScreenPrintk(yPos, "Hold Start to confirm (keyboard: F1, remote: Play)\n");
    centerScreenPrintk(yPos, "Press Back to cancel (keyboard: Esc)");

    while (true) {
        runBackgroundTasks();
        if (isStartPressed()) {
            debugSPIPrint(DEBUG_GENERAL_UI, "All correct buttons pressed. Accepting.\n");
            isConfirmed = true;
            break;
        }

        if (isBackPressed()) {
            break;
        }
    }
    BootVideoClearScreen(0, 0xffff);

    return isConfirmed;
}

bool ConfirmDialogOnce(const char* question) {
    if (strncmp(question, lastConfirmedQuestion, sizeof(lastConfirmedQuestion) - 1) == 0) {
        return true;
    }

    if (ConfirmDialog(question)) {
        strncpy(lastConfirmedQuestion, question, sizeof(lastConfirmedQuestion) - 1);
        return true;
    }
    return false;
}
