// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef _BootLCD_H_
#define _BootLCD_H_

#include "stdbool.h"
#include <stdint.h>

typedef struct _xLCD {
    int     enable;
    int     LineSize;
    int     nbLines;
    uint8_t LineStart[4]; // Address of its first character
    uint8_t LineOwner[4];
} __attribute__((packed)) _xLCD; // Will be know as xLCD from now on.

extern _xLCD              xLCD;

// Commands
#define DISP_CLEAR          0x01 // cmd: clear display command
#define DISP_HOME           0x02 // cmd: return cursor to home
#define DISP_ENTRY_MODE_SET 0x04 // cmd: enable cursor moving direction and enable the shift of entire display
#define DISP_S_FLAG         0x01
#define DISP_ID_FLAG        0x02
#define DISP_CONTROL        0x08 // cmd: display ON/OFF
#define DISP_D_FLAG         0x04 // display on
#define DISP_C_FLAG         0x02 // cursor on
#define DISP_B_FLAG         0x01 // blinking on
#define DISP_EXT_CONTROL    0x08 // RE_FLAG = 1
#define DISP_FW_FLAG        0x04 // RE_FLAG = 1
#define DISP_BW_FLAG        0x02 // RE_FLAG = 1
#define DISP_NW_FLAG        0x01 // RE_FLAG = 1
#define DISP_SHIFT          0x10 // cmd: set cursor moving and display shift control bit, and the direction without changing of ddram data
#define DISP_SC_FLAG        0x08
#define DISP_RL_FLAG        0x04
#define DISP_FUNCTION_SET   0x20 // cmd: set interface data length
#define DISP_DL_FLAG        0x10 // set interface data length: 8bit/4bit
#define DISP_N_FLAG         0x08 // number of display lines:2-line / 1-line
#define DISP_F_FLAG         0x04 // display font type 5x11 dots or 5x8 dots
#define DISP_RE_FLAG        0x04
#define DISP_CGRAM_SET      0x40 // cmd: set CGRAM address in address counter
#define DISP_SEGRAM_SET     0x40 // RE_FLAG = 1
#define DISP_DDRAM_SET      0x80 // cmd: set DDRAM address in address counter

#define CENTERSTRING 1
#define JUSTIFYLEFT  0

// Who owns the right to print onto the line
// Priority is as numerically represented (Script is more important than custom which is more important than system)
#define SYSTEM_OWNER 0 // System, base
#define CUSTOM_OWNER 1 // Custom string
#define SCRIPT_OWNER 2 // Script engine


void  BootLCDInit(void);
void  BootLCDSwitchType(void);
void  BootLCDUpdateLinesOwnership(uint8_t line, uint8_t fromScript);

// In percent
void  setLCDContrast(uint8_t value);
void  setLCDBacklight(uint8_t value);

char* getLCDCustomString(uint8_t line);

void  assertInitLCD(void);     // Turns it on or off, if that setting has changed
void  reloadLCDSettings(void); // Same, when any other setting can be different too
void  finishLCDText(void);     // Waits until the display has everything. It takes up to half a second.
void  initialLCDPrint(void);

// These do nothing when the LCD is off
void  WriteLCDCommand(uint8_t value);
// Lines that the display doesn't have are ignored. Text that is too long is cut.
void  WriteLCDLine(uint8_t line, bool centered, const char* lineText);
void  WriteLCDClearLine(uint8_t line);

#endif // _BootLCD_H_
