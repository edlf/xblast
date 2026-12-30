// SPDX-License-Identifier: GPL-2.0-or-later

#include "flashImage.h"
#include "BiosIdentifier.h"
#include "config.h"
#include "md5.h"
#include "string.h"

#define KB 1024

uint8_t image[1024 * KB];

void    makeOSImage(void) {
    struct BiosIdentifier* id = (struct BiosIdentifier*)&image[256 * KB - sizeof(struct BiosIdentifier)];
    MD5_CTX                md5;

    memset(image, 0xFF, sizeof(image));
    for (int i = 0; i < 150 * KB; i++) {
        image[i] = i * 13 + (i >> 9);
    }
    image[0]          = 0x09;
    image[3]          = 0xFF;
    id->HeaderVersion = CurrentHeaderVersion;
    id->Option1       = Option1_SaveSettingsLocationBit;
    id->BiosSize      = 150 * KB;
    strcpy(id->Name, PROG_NAME);
    MD5_Init(&md5);
    MD5_Update(&md5, image, id->BiosSize);
    MD5_Final(id->MD5Hash, &md5);
}

FlashErrorcodes finishFlash(void) {
    FlashProgress progress = Flash_getProgress();

    for (int i = 0; i < 50000000 && progress.currentFlashOp != FlashOp_Completed && progress.currentFlashOp != FlashOp_Error; i++) {
        Flash_executeFlashFSM();
        progress = Flash_getProgress();
    }
    Flash_freeFlashFSM();
    return progress.currentFlashOp == FlashOp_Completed ? FlashErrorcodes_NoError : progress.flashErrorCode;
}
