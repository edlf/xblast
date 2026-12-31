// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef TESTS_FAKES_H_
#define TESTS_FAKES_H_

#include "TextMenu.h"
#include "xblast/HardwareIdentifier.h"
#include <stdbool.h>
#include <stdint.h>

#define NO_MODCHIP 0

// The hardware. Set by resetXbox(), can be changed after.
typedef struct {
    XboxMotherboardRevision revision;
    bool                    canSplitTSOP;
    uint8_t                 fanSpeed; // What the SMC reports, and where a new speed goes
    bool                    diskFails;
    int                     writesLeft;          // The drive fails after that many writes, if not negative
    uint32_t                writeCount;          // Commands
    uint32_t                commandsBeforePower; // The power button is pressed during this one, 0 for never
    uint32_t                commandsAfterPower;
    uint32_t                writesHash; // Of their sectors and data, in this order
    uint32_t                readCount;  // Same
    uint32_t                flushCount;
    uint64_t                badSector;       // Can't be read. 0 if there's none.
    uint64_t                badUDMASector;   // Same, with UDMA
    uint64_t                wrongUDMASector; // Read or written with other data
    uint32_t                udmaReads, udmaWrites;
    int                     udmaMode;                  // 0 is UDMA2, nobody has changed it
    int                     badReadMode, badWriteMode; // From this UDMA mode on, everything fails. 0 if all of them work.
} FakeXbox;

typedef struct {
    uint32_t left, top, width, height;
} Rectangle;

extern FakeXbox    xbox;

// What the firmware did
extern char        screen[16384];       // All the text since clearScreen()
extern char        progressBar[100][8]; // The colors each percent had, by their first letter
extern Rectangle   scrollThumb;         // What moves on the last scroll bar that was drawn
extern uint32_t    scrollBarsDrawn;
extern const char* watchedText; // Where the last line that has it was drawn
extern uint32_t    watchedLeft, watchedTop, watchedColor;
extern uint32_t    fakeTime;          // In ms, what getMS() returns
extern uint32_t    runningTransfers;  // Of the hard drive, that a thread waits for
extern uint32_t    loopTime;          // In ms, how long each runBackgroundTasks() takes
extern char        menusShown[16384]; // "<Title>entry;entry;" for each menu
extern uint8_t     lastScript[65536];
extern uint32_t    lastScriptSize;
extern uint32_t    lastFlashedSize;
extern bool        isFlashingAllowed; // FlashFileFromBuffer() does it for real

extern uint32_t    failingAllocation; // 1 makes the next malloc() or calloc() return NULL, 2 the one after it. 0 for none.
extern bool        isDialogRefused;   // Cancels in ConfirmDialog(). Confirms by default.

// A console with default settings, a valid EEPROM and a blank master HDD.
void               resetXbox(uint16_t modchip, bool isXBE);
void               setModchip(uint16_t id, bool isPreEdition); // Instead of detecting it
void               formatDisk(void);
void               clearScreen(void);
bool               contains(const char* text, const char* what);

// OnScreenKeyboard() replaces the text with this one. NULL cancels.
extern const char* typedText;
extern char        editedText[64]; // What it was before

// What gets pressed on the controller: A, B, X, Y, u, d, l, r for the directions, < and > for the triggers. Back is
// pressed after the last one. Without it, every button is always pressed.
extern const char* buttons;
extern bool        areButtonsHeld; // As if each one was a repeat

// Selects entries in the menus that get opened by call: "E:|[XBlast]|file.bin". Fails if one isn't found.
#define SELECT(path, call)  \
    do {                    \
        startSelect(path);  \
        call;               \
        CHECK(endSelect()); \
    } while (0)
void            startSelect(const char* path);
bool            endSelect(void);

// Nothing is pressed until the screen was updated that many times.
extern uint32_t loopsBeforeButtons;
// stopWithError() returns here
extern uint32_t errorsShown;
extern char     lastError[200];

extern uint32_t buttonsIgnored; // How many times ignorePressedButtons() was called

// Called each time the screen is updated, if not NULL
extern void (*onLoop)(void);

// Called for each menu, instead of selecting something.
extern void (*onMenu)(TEXTMENU* menu);

#endif /* TESTS_FAKES_H_ */
