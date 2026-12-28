/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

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

typedef struct {
    const char   *keys[ROWS];
    const char   *shiftedKeys[ROWS];
    unsigned char textIndent; // In spaces, like the others
    unsigned char keyIndents[ROWS];
} Keyboard;

static const Keyboard keyboards[] = {
    [FULL_KEYBOARD] = {
                       .keys        = {"1234567890", "ABCDEFGHIJ", "KLMNOPQRST", "UVWXYZ,.';"},
                       .shiftedKeys = {"!@#$%?&*()", "abcdefghij", "klmnopqrst", "uvwxyz-+\":"},
                       .textIndent  = 17,
                       .keyIndents  = {11, 11, 11, 11},
                       },
    [IP_KEYPAD] = {
                       .keys       = {"123", "456", "789", " 0."}, // The space can't be selected
        .textIndent = 24,
                       .keyIndents = {46, 46, 46, 48}, // The space is narrower than the numbers
    },
    [HEX_KEYPAD] = {
                       .keys       = {"A123", "B456", "C789", "DEF0"},
                       .textIndent = 24,
                       .keyIndents = {34, 34, 34, 34},
                       },
    [DIGIT_KEYPAD] = {
                       .keys       = {"123", "456", "789", " 0 "}, // Like the IP one
        .textIndent = 24,
                       .keyIndents = {46, 46, 46, 48},
                       },
};

static void drawKeyboard(const Keyboard *keyboard, const char *const *keys, int selectedX, int selectedY, const char *string, unsigned char maxLength) {
    BootVideoClearScreen(&jpegBackdrop, 0, 0xffff);

    VIDEO_ATTR = 0xffffffff; // White
    if (keyboard == &keyboards[FULL_KEYBOARD]) {
        centerScreenPrintk(56, "Back=Cancel   Start=Confirm   B=Backspace   X=Space   Y=Shift");
    } else {
        centerScreenPrintk(56, "Back=Cancel   Start=Confirm   B=Backspace");
    }
    centerScreenPrintk(72, "Keyboard: type the text   Esc=Cancel   Enter=Confirm");

    VIDEO_ATTR        = 0xffff9f00; // Orangeish
    VIDEO_CURSOR_POSX = 75;
    VIDEO_CURSOR_POSY = 50;
    if (maxLength <= BIG_TEXT_LENGTH) {
        printk("\n\n\n\n\2%*s%s", keyboard->textIndent, "", string);
        printk("\n\n\n");
    } else {
        // As high as the big one. The length is hard to see when it's this long.
        printk("\n\n\n\n%*s%s", keyboard->textIndent, "", string);
        printk("\n\n%*s%u / %u", keyboard->textIndent, "", strlen(string), maxLength);
        printk("\n");
    }
    for (int y = 0; y < ROWS; y++) {
        printk("\n\n\n%*s", keyboard->keyIndents[y], "");
        for (int x = 0; keys[y][x] != '\0'; x++) {
            VIDEO_ATTR = (x == selectedX && y == selectedY) ? 0xffffef37 : 0xffffffff; // Yellow or white
            printk("\2%c    ", keys[y][x]);
        }
    }
}

static void addCharacter(char *string, unsigned char maxLength, char character) {
    unsigned int length = strlen(string);

    if (length < maxLength) {
        string[length]     = character;
        string[length + 1] = '\0';
    }
}

// Only allows what can become an IP address. The dot is added by itself once a number can't get longer.
static void addIPCharacter(char *string, unsigned char maxLength, char character) {
    char        *number = string; // The one being typed
    int          dots   = 0;
    unsigned int digits;

    for (char *c = string; *c != '\0'; c++) {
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

static void removeCharacter(char *string, unsigned char kbType) {
    unsigned int length = strlen(string);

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
static bool isOnKeyboard(const Keyboard *keyboard, char character) {
    for (int y = 0; y < ROWS; y++) {
        if (strchr(keyboard->keys[y], character) != NULL ||
            (keyboard->shiftedKeys[y] != NULL && strchr(keyboard->shiftedKeys[y], character) != NULL)) {
            return true;
        }
    }
    return false;
}

static void typeCharacter(char *string, unsigned char maxLength, unsigned char kbType, char character) {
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
bool OnScreenKeyboard(char *string, unsigned char maxLength, unsigned char line, unsigned char kbType) {
    const Keyboard    *keyboard = &keyboards[kbType];
    const char *const *keys     = keyboard->keys;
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

    BootVideoClearScreen(&jpegBackdrop, 0, 0xffff);
    VIDEO_CURSOR_POSX = 0;
    VIDEO_CURSOR_POSY = 0;
    return accepted;
}
