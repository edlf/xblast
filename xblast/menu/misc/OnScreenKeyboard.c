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

// What's being edited, and with what
typedef struct {
    uint8_t            kbType;
    const char* const* keys; // The ones on the screen, shifted or not
    int                x, y; // The selected key
    char*              string;
    uint8_t            maxLength;
} Editor;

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

static void drawKeyboard(const Editor* editor) {
    BootVideoClearScreen(0, 0xffff);

    VIDEO_ATTR = COLOR_WHITE;
    if (editor->kbType == FULL_KEYBOARD) {
        centerScreenPrintk(56, "Back=Cancel   Start=Confirm   B=Backspace   X=Space   Y=Shift");
    } else {
        centerScreenPrintk(56, "Back=Cancel   Start=Confirm   B=Backspace");
    }
    centerScreenPrintk(72, "Keyboard: type the text   Esc=Cancel   Enter=Confirm");

    VIDEO_ATTR = COLOR_ORANGE;
    if (editor->maxLength <= BIG_TEXT_LENGTH) {
        centerScreenPrintk(TEXT_TOP, "\2%s", editor->string);
    } else {
        // The length is hard to see when it's this long
        centerScreenPrintk(TEXT_TOP, "%s", editor->string);
        centerScreenPrintk(TEXT_TOP + 32, "%u / %u", strlen(editor->string), editor->maxLength);
    }
    for (int y = 0; y < ROWS; y++) {
        const int columns = strlen(editor->keys[y]);

        for (int x = 0; x < columns; x++) {
            const int middle = vmode.width / 2 + (2 * x - (columns - 1)) * COLUMN_WIDTH / 2;

            VIDEO_ATTR       = (x == editor->x && y == editor->y) ? COLOR_YELLOW : COLOR_WHITE;
            centerPrintK(middle, KEYS_TOP + y * ROW_HEIGHT, "\2%c", editor->keys[y][x]);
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

static void addKey(Editor* editor, char key) {
    if (editor->kbType == IP_KEYPAD) {
        addIPCharacter(editor->string, editor->maxLength, key);
    } else {
        addCharacter(editor->string, editor->maxLength, key);
    }
}

// From a USB keyboard. Returns true if there was something typed.
static bool useTypedCharacter(Editor* editor, char typed) {
    if (typed == 0) {
        return false;
    }
    if (editor->kbType == HEX_KEYPAD && typed >= 'a' && typed <= 'f') {
        typed -= 'a' - 'A';
    }

    if (typed == '\b') {
        removeCharacter(editor->string, editor->kbType);
    } else if (typed == ' ') { // In the layouts, it's where there's no key
        if (editor->kbType == FULL_KEYBOARD) {
            addKey(editor, ' ');
        }
    } else if (isOnKeyboard(&keyboards[editor->kbType], typed)) {
        addKey(editor, typed);
    }
    return true;
}

// Selects the next key in that direction. At the edges, it continues from the other side.
static void moveSelection(Editor* editor, int moveX, int moveY) {
    const int columns = strlen(editor->keys[0]);

    do {
        editor->x = (editor->x + moveX + columns) % columns;
        editor->y = (editor->y + moveY + ROWS) % ROWS;
    } while (editor->keys[editor->y][editor->x] == ' ');
}

static void toggleShift(Editor* editor) {
    const Keyboard* keyboard = &keyboards[editor->kbType];

    editor->keys             = editor->keys == keyboard->keys ? keyboard->shiftedKeys : keyboard->keys;
}

// Returns true if one was pressed
static bool useButtons(Editor* editor) {
    bool isPressed = false;

    if (editor->kbType == FULL_KEYBOARD) {
        if (isYPressed()) {
            toggleShift(editor);
            isPressed = true;
        }
        if (isXPressed()) {
            addKey(editor, ' ');
            isPressed = true;
        }
    }
    if (isBPressed()) {
        removeCharacter(editor->string, editor->kbType);
        isPressed = true;
    }
    if (isAPressed()) {
        addKey(editor, editor->keys[editor->y][editor->x]);
        isPressed = true;
    }

    if (isUpPressed()) {
        moveSelection(editor, 0, -1);
        isPressed = true;
    }
    if (isDownPressed()) {
        moveSelection(editor, 0, 1);
        isPressed = true;
    }
    if (isLeftPressed()) {
        moveSelection(editor, -1, 0);
        isPressed = true;
    }
    if (isRightPressed()) {
        moveSelection(editor, 1, 0);
        isPressed = true;
    }
    return isPressed;
}

// maxLength doesn't include the terminating character. "string" must be at least 1 byte longer.
bool OnScreenKeyboard(char* string, uint8_t maxLength, uint8_t line, uint8_t kbType) {
    Editor editor    = {.kbType = kbType, .keys = keyboards[kbType].keys, .string = string, .maxLength = maxLength};
    bool   isChanged = true;
    bool   accepted  = false;
    char   oldString[KEYBOARD_MAX_LENGTH + 1];

    strncpy(oldString, string, sizeof(oldString) - 1); // In case the user cancels
    oldString[sizeof(oldString) - 1] = '\0';

    while (cromwellLoop()) {
        char typed;

        if (isChanged) {
            drawKeyboard(&editor);
            if (xLCD.enable && xLCD.LineOwner[line] != SCRIPT_OWNER) {
                WriteLCDLine(line, JUSTIFYLEFT, string);
            }
        }

        // Before the buttons, which some of these keys are used for in the menus
        typed = UsbKeyBoardGetCharacter();

        if (typed == '\x1b' || isBackPressed()) { // Escape
            strcpy(string, oldString);
            break;
        }
        if (typed == '\n' || isStartPressed()) {
            accepted = true;
            break;
        }

        isChanged = useTypedCharacter(&editor, typed);
        if (useButtons(&editor)) {
            isChanged = true;
        }
    }

    BootVideoClearScreen(0, 0xffff);
    VIDEO_CURSOR_POSX = 0;
    VIDEO_CURSOR_POSY = 0;
    return accepted;
}
