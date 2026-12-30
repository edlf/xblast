// SPDX-License-Identifier: GPL-2.0-or-later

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
            BootVideoClearScreen(0, 0xffff);
            VIDEO_ATTR = COLOR_WHITE;
            UiHeader("Write LPC I/O");
            VIDEO_ATTR = line == 0 ? COLOR_YELLOW : COLOR_WHITE;
            printk("\n\n\2Address: 0x%04X", address);
            VIDEO_ATTR = line == 1 ? COLOR_YELLOW : COLOR_WHITE;
            printk("\n\n\2Data: 0x%02X", data);
            VIDEO_ATTR = line == 2 ? COLOR_YELLOW : COLOR_WHITE;
            printk("\n\n\2Send");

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
            BootVideoClearScreen(0, 0xffff);
            VIDEO_ATTR = COLOR_WHITE;
            UiHeader("Read LPC I/O");
            VIDEO_ATTR = line == 0 ? COLOR_YELLOW : COLOR_WHITE;
            printk("\n\n\2Address: 0x%04X", address);
            VIDEO_ATTR = line == 1 ? COLOR_YELLOW : COLOR_WHITE;
            printk("\n\n\2Send");

            VIDEO_ATTR = COLOR_WHITE;
            printk("\n\n\n\n\n\2Data: 0x%02X", data);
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
            BootVideoClearScreen(0, 0xffff);
            VIDEO_ATTR = COLOR_WHITE;
            UiHeader("Read SMBus");

            VIDEO_ATTR = line == 0 ? COLOR_YELLOW : COLOR_WHITE;
            printk("\n\n\2Address: 0x%02X", address);

            VIDEO_ATTR = line == 1 ? COLOR_YELLOW : COLOR_WHITE;
            printk("\n\n\2Register: 0x%02X", registerAddr);

            VIDEO_ATTR = line == 2 ? COLOR_YELLOW : COLOR_WHITE;
            printk("\n\n\2Count: 0x%02X", byteCount);

            VIDEO_ATTR = line == 3 ? COLOR_YELLOW : COLOR_WHITE;
            printk("\n\n\2Press A or Enter to execute.");

            if (error == ERR_SUCCESS) {
                VIDEO_ATTR = COLOR_WHITE;
                char    temp[100];
                uint8_t wroteCount = 0;
                for (i = 0; i < byteCount; i++) {
                    wroteCount += sprintf(temp + wroteCount, "%02X ", data[i]);
                    data[i] = '\0';
                }
                printk("\n\n\n\n\n\2Data: \2%s", temp);
            } else {
                VIDEO_ATTR = COLOR_RED;
                if (error == ERR_I2C_ERROR_BUS) {
                    printk("\n\n\n\n\n\2Data: i2c bus error!");
                } else {
                    printk("\n\n\n\n\n\2Data: i2c timeout error!");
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
    printk("\n\n\2GPO : 0b%u%u%u%u", GenPurposeIOs.GPO3, GenPurposeIOs.GPO2, GenPurposeIOs.GPO1, GenPurposeIOs.GPO0);
    printk("\n\n\2GPI : 0b%u%u", GenPurposeIOs.GPI1, GenPurposeIOs.GPI0);
    printk("\n\n\2A19Ctrl : 0b%u", GenPurposeIOs.A19BufEn);
    printk("\n\n\2EN_5V : 0b%u", GenPurposeIOs.EN_5V);
    UIFooter();
    return;
}

#define SETTINGS_COLUMN_WIDTH 240 // In pixels

// As in xblast.cfg. In two columns where they fit, or the page is too long for 480 lines.
void settingsPrintData(void* ignored) {
    const uint32_t secondColumn = vmode.xmargin + PAGE_MARGIN + SETTINGS_COLUMN_WIDTH;
    bool           hasRoom      = false; // Next to the last one

    UiHeader("Persistent settings");
    VIDEO_ATTR = COLOR_GRAY;

    for (int i = 0; i < NBTXTPARAMS; i++) {
        char line[CFG_LINE_SIZE];

        getCFGLine(&settingsPtrStruct, i, line);
        if (hasRoom && VIDEO_CURSOR_POSX < secondColumn && secondColumn + BootVideoGetStringTotalWidth(line) <= vmode.width - vmode.xmargin) {
            VIDEO_CURSOR_POSX = secondColumn;
            hasRoom           = false;
        } else {
            printk("\n");
            hasRoom = true;
        }
        printk("%s", line);
    }
    UIFooter();
}

void printBiosIdentifier(void* ignored) {
    uint8_t i;
    UiHeader("Print BIOS Identifier");

    struct BiosIdentifier biosID = getBiosIdentifierFromFlash();

    printk("\n\nMagic : %.4s", biosID.Magic);
    printk("\nHeader Version : %u", biosID.HeaderVersion);
    printk("\nXbox Version : %02X", biosID.XboxVersion);
    printk("\nVideo Encoder : %02X", biosID.VideoEncoder);
    printk("\nHeader Patch : %02X", biosID.HeaderPatch);
    printk("\nOption1 : %02X", biosID.Option1);
    printk("\nOption2 : %02X", biosID.Option2);
    printk("\nOption3 : %02X", biosID.Option3);
    printk("\nBios Size : %u", biosID.BiosSize);
    printk("\nName : %.32s", biosID.Name);
    printk("\nMD5 :");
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
