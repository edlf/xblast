// SPDX-License-Identifier: GPL-2.0-or-later

#include "BootVideo.h"
#include "drivers/usb/sys/xpad.h"
#include "lib/cromwell/cromString.h"
#include "string.h"
#include "tests.h"
#include "xblast/modchip/BootLCD.h"

// What to press. Any other character is searched on the keyboard, then selected.
#define UP         "\1"
#define DOWN       "\2"
#define LEFT       "\3"
#define RIGHT      "\4"
#define SHIFT      "\5"
#define SELECT_KEY "\6"
#define ERASE      "\b"
#define ACCEPT     "\n"
#define CANCEL     "\x1b"

static const char* presses;
static const char* typedKeys;    // On a USB keyboard, before the presses
static int         pressed;      // Button of this poll, or -1
static int         pressedState; // The same for Start and Back
static int         searchedKeys;
static bool        drawing;
static char        selectedKey;
static char        lcdText[32];
static _xLCD       keyboardLCD;

static int         printKeyboard(const char* format, ...) {
    char    text[256];
    va_list args;

    va_start(args, format);
    vsprintf(text, format, args);
    va_end(args);
    if (VIDEO_ATTR == COLOR_YELLOW && text[0] == '\2') {
        selectedKey = text[1];
    }
    return 0;
}

static void printLCD(uint8_t line, bool centered, const char* text) {
    if (line == 2) {
        strcpy(lcdText, text);
    }
}

static uint8_t pressNext(void) {
    static const char buttons[] = {TRIGGER_XPAD_PAD_UP, TRIGGER_XPAD_PAD_DOWN, TRIGGER_XPAD_PAD_LEFT,
                                   TRIGGER_XPAD_PAD_RIGHT, TRIGGER_XPAD_KEY_Y, TRIGGER_XPAD_KEY_A};
    const char        wanted    = *presses;

    pressed                     = -1;
    pressedState                = -1;
    if (*typedKeys != '\0') {
        return 1;
    }
    drawing = !drawing;
    if (drawing) {
        return 1; // What the last button did is only shown now
    }

    if (wanted == ACCEPT[0] || wanted == '\0') {
        pressedState = XPAD_STATE_START;
    } else if (wanted == CANCEL[0]) {
        pressedState = XPAD_STATE_BACK;
    } else if (wanted == ERASE[0]) {
        pressed = TRIGGER_XPAD_KEY_B;
    } else if (wanted == ' ') {
        pressed = TRIGGER_XPAD_KEY_X;
    } else if (wanted <= sizeof(buttons)) {
        pressed = buttons[wanted - 1];
    } else if (wanted == selectedKey) {
        pressed = TRIGGER_XPAD_KEY_A;
    } else {
        // Goes through the row, then the next one, then the same with shift
        searchedKeys++;
        pressed = searchedKeys % 50 == 0 ? TRIGGER_XPAD_KEY_Y : searchedKeys % 11 == 0 ? TRIGGER_XPAD_PAD_DOWN
                                                                                       : TRIGGER_XPAD_PAD_RIGHT;
        if (searchedKeys > 1000) {
            CHECK(!"the key exists");
            pressedState = XPAD_STATE_START;
        }
        return 1;
    }
    searchedKeys = 0;
    if (wanted != '\0') {
        presses++;
    }
    return 1;
}

static char nextTypedKey(void) {
    return *typedKeys != '\0' ? *typedKeys++ : 0;
}

static int isPressed(uint8_t button) {
    return button == pressed;
}

static int isStatePressed(uint8_t state) {
    return state == pressedState;
}

#define OnScreenKeyboard           keyboardUnderTest
#define cromwellLoop               pressNext
#define UsbKeyBoardGetCharacter    nextTypedKey
#define risefall_xpad_BUTTON       isPressed
#define risefall_xpad_STATE        isStatePressed
#define printk                     printKeyboard
#define centerScreenPrintk(y, ...) printKeyboard(__VA_ARGS__)
#define centerPrintK(x, y, ...)    ((void)(x), (void)(y), printKeyboard(__VA_ARGS__))
#define xLCD                       keyboardLCD
#define WriteLCDLine               printLCD
#include "xblast/menu/misc/OnScreenKeyboard.c"

static bool wasAccepted;

static bool typingGives(uint8_t kbType, const char* before, uint8_t maxLength, const char* typed, const char* keys, const char* after) {
    char text[KEYBOARD_MAX_LENGTH + 1];

    strcpy(text, before);
    typedKeys    = typed;
    presses      = keys;
    searchedKeys = 0;
    drawing      = false;
    lcdText[0]   = '\0';
    wasAccepted  = keyboardUnderTest(text, maxLength, 2, kbType);
    if (strcmp(text, after) != 0) {
        print("  \"%s\" instead of \"%s\"\n", text, after);
        return false;
    }
    return true;
}

static bool gives(uint8_t kbType, const char* before, uint8_t maxLength, const char* keys, const char* after) {
    return typingGives(kbType, before, maxLength, "", keys, after);
}

static void testFullKeyboard(void) {
    startTest("Keyboard: text");
    CHECK(gives(FULL_KEYBOARD, "", 20, "XBlast OS 1.0", "XBlast OS 1.0"));
    CHECK(gives(FULL_KEYBOARD, "", 20, "';,.$%-+\":", "';,.$%-+\":"));
    CHECK(gives(FULL_KEYBOARD, "ABC", 20, ERASE ERASE "D", "AD"));
    CHECK(gives(FULL_KEYBOARD, "A", 20, ERASE ERASE ERASE "B", "B"));
    CHECK(gives(FULL_KEYBOARD, "ABC", 20, "DEF" ERASE CANCEL, "ABC"));

    // Full, or already longer than allowed
    CHECK(gives(FULL_KEYBOARD, "", 8, "12345678 9", "12345678"));
    CHECK(gives(FULL_KEYBOARD, "1234567890", 8, "A ", "1234567890"));
    CHECK(gives(FULL_KEYBOARD, "1234567890", 8, ERASE ERASE ERASE "AB", "1234567A"));

    // From 1, around the edges
    CHECK(gives(FULL_KEYBOARD, "", 20, UP SELECT_KEY DOWN SELECT_KEY, "Z1"));
    CHECK(gives(FULL_KEYBOARD, "", 20, LEFT SELECT_KEY RIGHT SELECT_KEY, "01"));
    CHECK(gives(FULL_KEYBOARD, "", 20, SHIFT SELECT_KEY SHIFT SELECT_KEY, "!1"));
}

static void testIPKeypad(void) {
    startTest("Keyboard: IP address");
    CHECK(gives(IP_KEYPAD, "", 15, "10.0"
                                   "0"
                                   "1",
                "10.0.0.1"));
    CHECK(gives(IP_KEYPAD, "", 15, "1.2.3.4", "1.2.3.4"));
    CHECK(gives(IP_KEYPAD, "", 15, "255255255255", "255.255.255.255")); // The dots are added
    CHECK(gives(IP_KEYPAD, "", 15, "2552552550", "255.255.255.0"));
    CHECK(gives(IP_KEYPAD, "", 15, "192168999", "192.168.255."));

    // Nothing that can't become an address
    CHECK(gives(IP_KEYPAD, "", 15, ".0", ""));
    CHECK(gives(IP_KEYPAD, "", 15, "1..2", "1.2"));
    CHECK(gives(IP_KEYPAD, "", 15, "10..", "10."));
    CHECK(gives(IP_KEYPAD, "1.2.3.4", 15, ".", "1.2.3.4"));
    CHECK(gives(IP_KEYPAD, "1.2.3.255", 15, "1", "1.2.3.255"));

    // Erasing
    CHECK(gives(IP_KEYPAD, "192.", 15, ERASE ".", "192."));
    CHECK(gives(IP_KEYPAD, "192.", 15, ERASE "5", "192"));
    CHECK(gives(IP_KEYPAD, "10.0.", 15, ERASE, "10.")); // Together with the 0
    CHECK(gives(IP_KEYPAD, "1.2.3.4", 15, ERASE ERASE CANCEL, "1.2.3.4"));

    // Skips the empty key, on the left of 0
    CHECK(gives(IP_KEYPAD, "", 15, UP SELECT_KEY DOWN SELECT_KEY, "71"));
    CHECK(gives(IP_KEYPAD, "1", 15, RIGHT UP LEFT SELECT_KEY RIGHT SELECT_KEY, "1.0."));
}

static void testHexKeypad(void) {
    startTest("Keyboard: MAC address");
    CHECK(gives(HEX_KEYPAD, "", 12, "0123456789ABCDEF", "0123456789AB"));
    CHECK(gives(HEX_KEYPAD, "", 12, "CDEF" SHIFT, "CDEF"));
    CHECK(gives(HEX_KEYPAD, "", 12, UP SELECT_KEY LEFT SELECT_KEY, "D0"));
}

static void testDigitKeypad(void) {
    startTest("Keyboard: serial number");
    CHECK(gives(DIGIT_KEYPAD, "", 12, "0123456789012", "012345678901"));

    // Around the empty keys next to 0
    CHECK(gives(DIGIT_KEYPAD, "", 12, UP SELECT_KEY DOWN SELECT_KEY, "71"));
    CHECK(gives(DIGIT_KEYPAD, "", 12, RIGHT UP LEFT SELECT_KEY RIGHT SELECT_KEY, "00"));
}

static void testTyping(void) {
    static const char key[] = "0123456789ABCDEF0123456789ABCDEF";

    startTest("Keyboard: typing on a USB keyboard");
    // Letters that are also buttons in the menus
    CHECK(typingGives(FULL_KEYBOARD, "", 20, "XBlast baxyskw S", "", "XBlast baxyskw S") && wasAccepted);
    CHECK(typingGives(FULL_KEYBOARD, "Old", 20, "\b\bK 2.0!\nmore", "", "OK 2.0!") && wasAccepted);
    CHECK(typingGives(FULL_KEYBOARD, "Old", 20, "New\x1bmore", "", "Old") && wasAccepted == false);
    CHECK(typingGives(FULL_KEYBOARD, "", 20, "a=[b]_\\|~c", "", "abc")); // The ones that aren't on the screen
    CHECK(typingGives(FULL_KEYBOARD, "", 4, "abcdef", "", "abcd"));
    CHECK(typingGives(FULL_KEYBOARD, "", 20, "ab", ERASE "1", "a1")); // Both can be used

    CHECK(typingGives(HEX_KEYPAD, "", 32, "0123456789abcdefghxyz 0123456789ABCDEFabc\n", "", key) && wasAccepted);
    CHECK(typingGives(HEX_KEYPAD, key, 32, "\b\b\b1\x1b", "", key) && wasAccepted == false);
    CHECK(gives(HEX_KEYPAD, key, 32, ERASE ERASE CANCEL, key) && wasAccepted == false);
    CHECK(typingGives(DIGIT_KEYPAD, "", 12, "12a b.34567890123", "", "123456789012"));

    CHECK(typingGives(IP_KEYPAD, "", 15, "192.168.1.20\n", "", "192.168.1.20"));
    CHECK(typingGives(IP_KEYPAD, "", 15, "19216812 a", "", "192.168.12"));
    CHECK(typingGives(IP_KEYPAD, "1.2.3.4", 15, "\b5", "", "1.2.3.5"));
}

static void testLCD(void) {
    startTest("Keyboard: LCD");
    keyboardLCD.enable = 1;
    CHECK(gives(FULL_KEYBOARD, "AB", 20, "C", "ABC") && strcmp(lcdText, "ABC") == 0);
    keyboardLCD.LineOwner[2] = SCRIPT_OWNER;
    CHECK(gives(FULL_KEYBOARD, "AB", 20, "C", "ABC") && lcdText[0] == '\0');
    keyboardLCD.enable = 0;
}

void testKeyboard(void) {
    testFullKeyboard();
    testIPKeypad();
    testHexKeypad();
    testDigitKeypad();
    testTyping();
    testLCD();
}
