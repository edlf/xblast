// SPDX-License-Identifier: GPL-2.0-or-later

#include "OnScreenKeyboard.h"
#include "BootVideo.h"
#include "NetworkMenuActions.h"
#include "drivers/usb/sys/usbkey.h"
#include "drivers/usb/sys/xpad.h"
#include "lib/cromwell/cromString.h"
#include "lib/cromwell/cromSystem.h"
#include "string.h"
#include "video.h"
#include "xblast/modchip/BootLCD.h"

#define ROWS 4

// Longer texts are only as wide as the screen with the small font
#define BIG_TEXT_LENGTH 20

// In pixels. The keys are in the center.
#define TEXT_TOP     114
#define KEYS_TOP     226
#define ROW_HEIGHT   64
#define COLUMN_WIDTH 48

typedef struct {
    const char* keys[ROWS];
    const char* shiftedKeys[ROWS];
} Keyboard;

// Keys that are a space can't be selected
// clang-format off
static const Keyboard keyboards[] = {
    [FULL_KEYBOARD] = {
        .keys        = {"1234567890", "QWERTYUIOP", "ASDFGHJKL;", "ZXCVBNM,.'"},
        .shiftedKeys = {"!@#$%?&*()", "qwertyuiop", "asdfghjkl:", "zxcvbnm-+\""},
    },
    [IP_KEYPAD]    = {.keys = {"123", "456", "789", " 0."}},
    [HEX_KEYPAD]   = {.keys = {"A123", "B456", "C789", "DEF0"}},
    [DIGIT_KEYPAD] = {.keys = {"123", "456", "789", " 0 "}},
};
// clang-format on

static void drawKeyboard(const Keyboard* keyboard, const char* const* keys, int selectedX, int selectedY, const char* string, uint8_t maxLength) {
    BootVideoClearScreen(0, 0xffff);

    VIDEO_ATTR = COLOR_WHITE;
    if (keyboard == &keyboards[FULL_KEYBOARD]) {
        centerScreenPrintk(56, "Back=Cancel   Start=Confirm   B=Backspace   X=Space   Y=Shift");
    } else {
        centerScreenPrintk(56, "Back=Cancel   Start=Confirm   B=Backspace");
    }
    centerScreenPrintk(72, "Keyboard: type the text   Esc=Cancel   Enter=Confirm");

    VIDEO_ATTR = COLOR_ORANGE;
    if (maxLength <= BIG_TEXT_LENGTH) {
        centerScreenPrintk(TEXT_TOP, "\2%s", string);
    } else {
        // The length is hard to see when it's this long
        centerScreenPrintk(TEXT_TOP, "%s", string);
        centerScreenPrintk(TEXT_TOP + 32, "%u / %u", strlen(string), maxLength);
    }
    for (int y = 0; y < ROWS; y++) {
        const int columns = strlen(keys[y]);

        for (int x = 0; x < columns; x++) {
            const int middle = vmode.width / 2 + (2 * x - (columns - 1)) * COLUMN_WIDTH / 2;

            VIDEO_ATTR       = (x == selectedX && y == selectedY) ? COLOR_YELLOW : COLOR_WHITE;
            centerPrintK(middle, KEYS_TOP + y * ROW_HEIGHT, "\2%c", keys[y][x]);
        }
    }
}

static void addCharacter(char* string, uint8_t maxLength, char character) {
    uint32_t length = strlen(string);

    if (length < maxLength) {
        string[length]     = character;
        string[length + 1] = '\0';
    }
}

// Only allows what can become an IP address. The dot is added by itself once a number can't get longer.
static void addIPCharacter(char* string, uint8_t maxLength, char character) {
    char*    number = string; // The one being typed
    int      dots   = 0;
    uint32_t digits;

    for (char* c = string; *c != '\0'; c++) {
        if (*c == '.') {
            number = c + 1;
            dots++;
        }
    }
    digits = strlen(number);

    if (character == '.') {
        if (digits > 0 && dots < 3) {
            addCharacter(string, maxLength, '.');
        }
        return;
    }

    if (digits >= 3 || (string[0] == '\0' && character == '0')) {
        return;
    }
    addCharacter(string, maxLength, character);
    if (myAtoi(number) > 255) {
        strcpy(number, "255");
    }
    if (dots < 3 && (digits == 2 || strcmp(number, "0") == 0)) {
        addCharacter(string, maxLength, '.');
    }
}

static void removeCharacter(char* string, uint8_t kbType) {
    uint32_t length = strlen(string);

    if (length == 0) {
        return;
    }
    string[--length] = '\0';
    // The dot after a 0 was added with it
    if (kbType == IP_KEYPAD && length > 2 && string[length - 1] == '0' && string[length - 2] == '.') {
        string[length - 1] = '\0';
    }
}

// Only what can also be selected on the screen
static bool isOnKeyboard(const Keyboard* keyboard, char character) {
    for (int y = 0; y < ROWS; y++) {
        if (strchr(keyboard->keys[y], character) != NULL ||
            (keyboard->shiftedKeys[y] != NULL && strchr(keyboard->shiftedKeys[y], character) != NULL)) {
            return true;
        }
    }
    return false;
}

static void typeCharacter(char* string, uint8_t maxLength, uint8_t kbType, char character) {
    if (kbType == HEX_KEYPAD && character >= 'a' && character <= 'f') {
        character -= 'a' - 'A';
    }

    if (character == ' ') { // In the layouts, it's where there's no key
        if (kbType == FULL_KEYBOARD) {
            addCharacter(string, maxLength, character);
        }
    } else if (isOnKeyboard(&keyboards[kbType], character)) {
        if (kbType == IP_KEYPAD) {
            addIPCharacter(string, maxLength, character);
        } else {
            addCharacter(string, maxLength, character);
        }
    }
}

// maxLength doesn't include the terminating character. "string" must be at least 1 byte longer.
bool OnScreenKeyboard(char* string, uint8_t maxLength, uint8_t line, uint8_t kbType) {
    const Keyboard*    keyboard = &keyboards[kbType];
    const char* const* keys     = keyboard->keys;
    const int          columns  = strlen(keys[0]);
    int                x        = 0;
    int                y        = 0;
    bool               refresh  = true;
    bool               accepted = false;
    char               typed;
    char               oldString[KEYBOARD_MAX_LENGTH + 1];

    strncpy(oldString, string, sizeof(oldString) - 1); // In case the user cancels
    oldString[sizeof(oldString) - 1] = '\0';

    while (cromwellLoop()) {
        if (refresh) {
            drawKeyboard(keyboard, keys, x, y, string, maxLength);
            if (xLCD.enable == 1 && xLCD.LineOwner[line] != SCRIPT_OWNER) {
                xLCD.PrintLine(line, JUSTIFYLEFT, string);
            }
            refresh = false;
        }

        // Before the buttons, which some of these keys are used for in the menus
        typed = UsbKeyBoardGetCharacter();

        if (typed == '\x1b' || risefall_xpad_STATE(XPAD_STATE_BACK)) { // Cancel
            strcpy(string, oldString);
            break;
        }

        if (typed == '\n' || risefall_xpad_STATE(XPAD_STATE_START)) { // Accept
            accepted = true;
            break;
        }

        if (typed == '\b') {
            removeCharacter(string, kbType);
            refresh = true;
        } else if (typed != 0) {
            typeCharacter(string, maxLength, kbType, typed);
            refresh = true;
        }

        if (kbType == FULL_KEYBOARD) {
            if (risefall_xpad_BUTTON(TRIGGER_XPAD_KEY_Y) == 1) { // Shift
                keys    = (keys == keyboard->keys) ? keyboard->shiftedKeys : keyboard->keys;
                refresh = true;
            }

            if (risefall_xpad_BUTTON(TRIGGER_XPAD_KEY_X) == 1) { // Space
                addCharacter(string, maxLength, ' ');
                refresh = true;
            }
        }

        if (risefall_xpad_BUTTON(TRIGGER_XPAD_KEY_B) == 1) { // Backspace
            removeCharacter(string, kbType);
            refresh = true;
        }

        if (risefall_xpad_BUTTON(TRIGGER_XPAD_KEY_A) == 1) { // Select character
            if (kbType == IP_KEYPAD) {
                addIPCharacter(string, maxLength, keys[y][x]);
            } else {
                addCharacter(string, maxLength, keys[y][x]);
            }
            refresh = true;
        }

        // At the edges, continue from the other side
        if (risefall_xpad_BUTTON(TRIGGER_XPAD_PAD_UP) == 1) {
            do {
                y = (y + ROWS - 1) % ROWS;
            } while (keys[y][x] == ' ');
            refresh = true;
        }

        if (risefall_xpad_BUTTON(TRIGGER_XPAD_PAD_DOWN) == 1) {
            do {
                y = (y + 1) % ROWS;
            } while (keys[y][x] == ' ');
            refresh = true;
        }

        if (risefall_xpad_BUTTON(TRIGGER_XPAD_PAD_LEFT) == 1) {
            do {
                x = (x + columns - 1) % columns;
            } while (keys[y][x] == ' ');
            refresh = true;
        }

        if (risefall_xpad_BUTTON(TRIGGER_XPAD_PAD_RIGHT) == 1) {
            do {
                x = (x + 1) % columns;
            } while (keys[y][x] == ' ');
            refresh = true;
        }
    }

    BootVideoClearScreen(0, 0xffff);
    VIDEO_CURSOR_POSX = 0;
    VIDEO_CURSOR_POSY = 0;
    return accepted;
}
