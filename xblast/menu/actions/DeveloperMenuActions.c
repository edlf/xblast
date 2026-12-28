/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/
#include "DeveloperMenuActions.h"
#include "BootVideo.h"
#include "FlashDriver.h"
#include "MenuActions.h"
#include "drivers/usb/sys/xpad.h"
#include "i2c.h"
#include "lib/cromwell/cromString.h"
#include "lib/cromwell/cromSystem.h"
#include "lpcmod_v1.h"
#include "string.h"
#include "video.h"
#include "xblast/modchip/BootLPCMod.h"
#include "xblast/modchip/XeniumBanks.h"
#include "xblast/settings/xblastSettingsImportExport.h"

void LPCIOWrite(void* ignored) {
    uint16_t address = 0x00FF;
    uint8_t  data    = 0x00;
    uint8_t  line    = 0;
    bool     refresh = true;

    while (cromwellLoop()) {
        if (refresh) {
            BootVideoClearScreen(&jpegBackdrop, 0, 0xffff);
            VIDEO_ATTR = COLOR_WHITE;
            UiHeader("Write LPC I/O");
            VIDEO_ATTR = line == 0 ? COLOR_YELLOW : COLOR_WHITE;
            printk("\n\n\2           Address : 0x%04X", address);
            VIDEO_ATTR = line == 1 ? COLOR_YELLOW : COLOR_WHITE;
            printk("\n\n\2           Data    : 0x%02X", data);
            VIDEO_ATTR = line == 2 ? COLOR_YELLOW : COLOR_WHITE;
            printk("\n\n\2           Send");

            refresh = false;
        }

        if (risefall_xpad_BUTTON(TRIGGER_XPAD_KEY_A) == 1 || risefall_xpad_STATE(XPAD_STATE_START) == 1) {
            if (line == 0) {
                address += 16;
            } else if (line == 1) {
                data += 16;
            } else if (line == 2) {
                WriteToIO(address, data);
            }

            refresh = true;
        } else if (risefall_xpad_BUTTON(TRIGGER_XPAD_PAD_RIGHT) == 1 || risefall_xpad_BUTTON(TRIGGER_XPAD_TRIGGER_RIGHT) == 1) {
            if (line == 0) {
                address += 1;
            } else if (line == 1 || line == 2) {
                data += 1;
            }

            refresh = true;
        } else if (risefall_xpad_BUTTON(TRIGGER_XPAD_PAD_LEFT) == 1 || risefall_xpad_BUTTON(TRIGGER_XPAD_TRIGGER_LEFT) == 1) {
            if (line == 0) {
                address -= 1;
            } else if (line == 1 || line == 2) {
                data -= 1;
            }

            refresh = true;
        } else if (risefall_xpad_BUTTON(TRIGGER_XPAD_KEY_Y)) {
            address += 0x1000;

            refresh = true;
        } else if (risefall_xpad_BUTTON(TRIGGER_XPAD_KEY_X)) {
            address -= 0x1000;

            refresh = true;
        } else if (risefall_xpad_BUTTON(TRIGGER_XPAD_PAD_DOWN) == 1) {
            if (line < 2) {
                line += 1;
            }

            refresh = true;
        } else if (risefall_xpad_BUTTON(TRIGGER_XPAD_PAD_UP) == 1) {
            if (line > 0) {
                line -= 1;
            }

            refresh = true;
        } else if (risefall_xpad_BUTTON(TRIGGER_XPAD_KEY_B) == 1 || risefall_xpad_STATE(XPAD_STATE_BACK) == 1) {
            break;
        }
    }
}

void LPCIORead(void* ignored) {
    uint16_t address = 0x00FF;
    uint8_t  data    = 0x00;
    uint8_t  line    = 0;
    bool     refresh = true;
    while (cromwellLoop()) {
        if (refresh) {
            BootVideoClearScreen(&jpegBackdrop, 0, 0xffff);
            VIDEO_ATTR = COLOR_WHITE;
            UiHeader("Read LPC I/O");
            VIDEO_ATTR = line == 0 ? COLOR_YELLOW : COLOR_WHITE;
            printk("\n\n\2           Address : 0x%04X", address);
            VIDEO_ATTR = line == 1 ? COLOR_YELLOW : COLOR_WHITE;
            printk("\n\n\2           Send");

            VIDEO_ATTR = COLOR_WHITE;
            printk("\n\n\n\n\n\2           Data    : 0x%02X", data);
            refresh = false;
        }

        if (risefall_xpad_BUTTON(TRIGGER_XPAD_KEY_A) == 1 || risefall_xpad_STATE(XPAD_STATE_START) == 1) {
            if (line == 0) {
                address += 16;
            } else if (line == 1) {
                data = ReadFromIO(address);
            }

            refresh = true;
        } else if (risefall_xpad_BUTTON(TRIGGER_XPAD_PAD_RIGHT) == 1 || risefall_xpad_BUTTON(TRIGGER_XPAD_TRIGGER_RIGHT) == 1) {
            address += 1;

            refresh = true;
        } else if (risefall_xpad_BUTTON(TRIGGER_XPAD_PAD_LEFT) == 1 || risefall_xpad_BUTTON(TRIGGER_XPAD_TRIGGER_LEFT) == 1) {
            address -= 1;

            refresh = true;
        } else if (risefall_xpad_BUTTON(TRIGGER_XPAD_KEY_Y)) {
            address += 0x1000;

            refresh = true;
        } else if (risefall_xpad_BUTTON(TRIGGER_XPAD_KEY_X)) {
            address -= 0x1000;

            refresh = true;
        } else if (risefall_xpad_BUTTON(TRIGGER_XPAD_PAD_DOWN) == 1) {
            if (line < 1) {
                line += 1;
            }

            refresh = true;
        } else if (risefall_xpad_BUTTON(TRIGGER_XPAD_PAD_UP) == 1) {
            if (line > 0) {
                line -= 1;
            }

            refresh = true;
        } else if (risefall_xpad_BUTTON(TRIGGER_XPAD_KEY_B) == 1 || risefall_xpad_STATE(XPAD_STATE_BACK) == 1) {
            break;
        }
    }
    return;
}

void SMBusRead(void* ignored) {
    uint8_t  address      = 0x00;
    uint8_t  registerAddr = 0x00;
    uint8_t  byteCount    = 1;
    uint32_t data[16]     = {0};
    uint8_t  line         = 0;
    uint32_t error        = ERR_SUCCESS;
    uint8_t  i;
    bool     refresh = true;

    while (cromwellLoop()) {
        if (refresh) {
            BootVideoClearScreen(&jpegBackdrop, 0, 0xffff);
            VIDEO_ATTR = COLOR_WHITE;
            UiHeader("Read SMBus");

            VIDEO_ATTR = line == 0 ? COLOR_YELLOW : COLOR_WHITE;
            printk("\n\n\2           Address  : 0x%02X", address);

            VIDEO_ATTR = line == 1 ? COLOR_YELLOW : COLOR_WHITE;
            printk("\n\n\2           Register  : 0x%02X", registerAddr);

            VIDEO_ATTR = line == 2 ? COLOR_YELLOW : COLOR_WHITE;
            printk("\n\n\2           Count     : 0x%02X", byteCount);

            VIDEO_ATTR = line == 3 ? COLOR_YELLOW : COLOR_WHITE;
            printk("\n\n\2           Press A or Enter to execute.");

            if (error == ERR_SUCCESS) {
                VIDEO_ATTR = COLOR_WHITE;
                char    temp[100];
                uint8_t wroteCount = 0;
                for (i = 0; i < byteCount; i++) {
                    wroteCount += sprintf(temp + wroteCount, "%02X ", data[i]);
                    data[i] = '\0';
                }
                printk("\n\n\n\n\n\2           Data      : \2%s", temp);
            } else {
                VIDEO_ATTR = COLOR_RED;
                if (error == ERR_I2C_ERROR_BUS) {
                    printk("\n\n\n\n\n\2           Data    : i2c bus error!");
                } else {
                    printk("\n\n\n\n\n\2           Data    : i2c timeout error!");
                }
            }

            refresh = false;
        }
        if (risefall_xpad_BUTTON(TRIGGER_XPAD_KEY_A) == 1 || risefall_xpad_STATE(XPAD_STATE_START) == 1) {
            for (i = 0; i < byteCount; i++) {
                error = ReadfromSMBus(address, registerAddr + i, 1, data + i);
                if (error != ERR_SUCCESS) {
                    break;
                }
            }

            refresh = true;
        } else if (risefall_xpad_BUTTON(TRIGGER_XPAD_PAD_RIGHT) == 1 || risefall_xpad_BUTTON(TRIGGER_XPAD_TRIGGER_RIGHT) == 1) {
            if (line == 0) {
                address = (address + 0x01) & 0x7f;
            } else if (line == 1) {
                registerAddr += 0x01;
            } else if (line == 2) {
                if (byteCount < 16) {
                    byteCount += 1;
                }
            }

            refresh = true;
        } else if (risefall_xpad_BUTTON(TRIGGER_XPAD_PAD_LEFT) == 1 || risefall_xpad_BUTTON(TRIGGER_XPAD_TRIGGER_LEFT) == 1) {
            if (line == 0) {
                address = (address - 0x01) & 0x7f;
            } else if (line == 1) {
                registerAddr -= 0x01;
            } else if (line == 2) {
                if (byteCount > 1) {
                    byteCount = byteCount - 0x01;
                }
            }

            refresh = true;
        } else if (risefall_xpad_BUTTON(TRIGGER_XPAD_KEY_Y)) {
            if (line == 0) {
                address = (address + 0x10) & 0x7f;
            } else if (line == 1) {
                registerAddr += 0x10;
            }

            refresh = true;
        } else if (risefall_xpad_BUTTON(TRIGGER_XPAD_KEY_X)) {
            if (line == 0) {
                address = (address - 0x10) & 0x7f;
            } else if (line == 1) {
                registerAddr -= 0x10;
            } else if (line == 2) {
                byteCount = byteCount > 4 ? byteCount - 4 : 1;
            }

            refresh = true;
        } else if (risefall_xpad_BUTTON(TRIGGER_XPAD_PAD_DOWN) == 1) {
            if (line < 2) {
                line += 1;
            }

            refresh = true;
        } else if (risefall_xpad_BUTTON(TRIGGER_XPAD_PAD_UP) == 1) {
            if (line > 0) {
                line -= 1;
            }

            refresh = true;
        } else if (risefall_xpad_BUTTON(TRIGGER_XPAD_KEY_B) == 1 || risefall_xpad_STATE(XPAD_STATE_BACK) == 1) {
            break;
        }
    }
}

void GPIORead(void* ignored) {

    UiHeader("Read GPI/O");
    LPCMod_ReadIO(NULL);
    printk("\n\n\2           GPO : 0b%u%u%u%u", GenPurposeIOs.GPO3, GenPurposeIOs.GPO2, GenPurposeIOs.GPO1, GenPurposeIOs.GPO0);
    printk("\n\n\2           GPI : 0b%u%u", GenPurposeIOs.GPI1, GenPurposeIOs.GPI0);
    printk("\n\n\2           A19Ctrl : 0b%u", GenPurposeIOs.A19BufEn);
    printk("\n\n\2           EN_5V : 0b%u", GenPurposeIOs.EN_5V);
    UIFooter();
    return;
}

// As in xblast.cfg
void settingsPrintData(void* ignored) {
    VIDEO_ATTR = COLOR_YELLOW;
    printk("\n           Persistent settings\n");
    VIDEO_ATTR = COLOR_GRAY;

    for (int i = 0; i < NBTXTPARAMS; i++) {
        const bool isText = i >= TEXTPARAMGROUP && i < SPECIALPARAMGROUP;
        char       line[CFG_LINE_SIZE];

        if (isText || i % 2 == 0) { // The others are shown in pairs
            printk("\n");
        }
        getCFGLine(&settingsPtrStruct, i, line);
        printk("           %s", line);
    }
    UIFooter();
}

void printBiosIdentifier(void* ignored) {
    uint8_t i;
    UiHeader("Print BIOS Identifier");

    struct BiosIdentifier biosID = getBiosIdentifierFromFlash();

    printk("\n\n           Magic : %s", biosID.Magic);
    printk("\n           Header Version : %u", biosID.HeaderVersion);
    printk("\n           Xbox Version : %02X", biosID.XboxVersion);
    printk("\n           Xbox Version : %02X", biosID.VideoEncoder);
    printk("\n           Header Patch : %02X", biosID.HeaderPatch);
    printk("\n           Option1 : %02X", biosID.Option1);
    printk("\n           Option2 : %02X", biosID.Option2);
    printk("\n           Option3 : %02X", biosID.Option3);
    printk("\n           Bios Size : %u", biosID.BiosSize);
    printk("\n           Bios Size : %s", biosID.Name);
    printk("\n           MD5 :");
    for (i = 0; i < 16; i++) {
        printk(" %02X", biosID.MD5Hash[i]);
    }

    UIFooter();
}

void printXeniumBanks(void* ignored) {
    UiHeader("Xenium banks");
    VIDEO_ATTR = COLOR_GRAY;
#ifdef DEV_FEATURES
    XeniumBanks_print();
#endif
    UIFooter();
}
