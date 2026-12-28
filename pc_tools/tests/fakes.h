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
    unsigned char           fanSpeed; // What the SMC reports, and where a new speed goes
    bool                    diskFails;
    int                     writesLeft; // The drive fails after that many writes, if not negative
} FakeXbox;

extern FakeXbox      xbox;

// What the firmware did
extern char          screen[16384];     // All the text since clearScreen()
extern char          menusShown[16384]; // "<Title>entry;entry;" for each menu
extern unsigned char lastScript[65536];
extern unsigned int  lastScriptSize;
extern unsigned int  lastFlashedSize;

extern bool          isDialogRefused; // What ConfirmDialog() answers. Confirms by default.

// A console with default settings, a valid EEPROM and a blank master HDD.
void                 resetXbox(unsigned short modchip, bool isXBE);
void                 formatDisk(void);
void                 clearScreen(void);
bool                 contains(const char *text, const char *what);

// OnScreenKeyboard() replaces the text with this one. NULL cancels.
extern const char   *typedText;
extern char          editedText[64]; // What it was before

// Selects entries in the menus that get opened by call: "E:|[XBlast]|file.bin". Fails if one isn't found.
#define SELECT(path, call)  \
    do {                    \
        startSelect(path);  \
        call;               \
        CHECK(endSelect()); \
    } while (0)
void startSelect(const char *path);
bool endSelect(void);

// Called for each menu, instead of selecting something.
extern void (*onMenu)(TEXTMENU *menu);

#endif /* TESTS_FAKES_H_ */
