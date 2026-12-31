// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef _XPAD_H_
#define _XPAD_H_

#include <stdbool.h>
#include <stdint.h>

/* What's held down. All the controllers share it. */
struct xpad_data {
    int16_t stick_left_x;
    int16_t stick_left_y;
    int16_t stick_right_x;
    int16_t stick_right_y;
    int16_t trig_left;
    int16_t trig_right;
    char    pad;     /* 1 up 2 down 4 left 8 right */
    char    state;   /* 1 start 2 back 4 stick_left 8 stick_right */
    uint8_t keys[6]; /* A B X Y Black White */
};

extern struct xpad_data XPAD_current;

void                    XPADInit(void);

#define XPAD_PAD_UP    1
#define XPAD_PAD_DOWN  2
#define XPAD_PAD_LEFT  4
#define XPAD_PAD_RIGHT 8

#define XPAD_STATE_START 1
#define XPAD_STATE_BACK  2
#define XPAD_STATE_LEFT  4
#define XPAD_STATE_RIGHT 8

#define TRIGGER_XPAD_KEY_A     0
#define TRIGGER_XPAD_KEY_B     1
#define TRIGGER_XPAD_KEY_X     2
#define TRIGGER_XPAD_KEY_Y     3
#define TRIGGER_XPAD_KEY_BLACK 4
#define TRIGGER_XPAD_KEY_WHITE 5

#define TRIGGER_XPAD_PAD_UP    6
#define TRIGGER_XPAD_PAD_DOWN  7
#define TRIGGER_XPAD_PAD_LEFT  8
#define TRIGGER_XPAD_PAD_RIGHT 9

#define TRIGGER_XPAD_TRIGGER_RIGHT 11
#define TRIGGER_XPAD_TRIGGER_LEFT  12

// Left stick. Page Up and Page Down on a keyboard, if they're checked before the triggers.
#define TRIGGER_XPAD_STICK_UP   13
#define TRIGGER_XPAD_STICK_DOWN 14

// Only on a keyboard
#define TRIGGER_XPAD_HOME 15
#define TRIGGER_XPAD_END  16

/*
 * What menus use to see if something is pressed, also on the keyboard and the DVD remote.
 *
 * For one of the TRIGGER_XPAD_ or XPAD_STATE_ values. Most code can use the functions below that have the name of
 * the button.
 */

// True once each time the button gets pressed. The triggers are true for as long as they are held down.
bool               isButtonPressed(uint8_t button);
// The same for Start and Back
bool               isStatePressed(uint8_t state);
// Same as isButtonPressed, but true again at regular intervals while a direction is held
bool               isButtonPressedOrRepeated(uint8_t button);
// After one of those was true: is the button held down, instead of just pressed? Lists don't go around at the end then.
bool               isButtonRepeated(void);
// The button has to be pressed again before it repeats. Call it when changing screen.
void               stopButtonRepeat(void);
// Forgets what was pressed
void               forgetPressedButtons(void);
// On the controllers, the keyboard or the remote. Also what has no use in the menus.
bool               isAnythingPressed(void);
// What's pressed now does nothing, it has to be released and pressed again
void               ignorePressedButtons(void);

// True once each time it gets pressed
static inline bool isAPressed(void) {
    return isButtonPressed(TRIGGER_XPAD_KEY_A);
}

static inline bool isBPressed(void) {
    return isButtonPressed(TRIGGER_XPAD_KEY_B);
}

static inline bool isXPressed(void) {
    return isButtonPressed(TRIGGER_XPAD_KEY_X);
}

static inline bool isYPressed(void) {
    return isButtonPressed(TRIGGER_XPAD_KEY_Y);
}

static inline bool isBlackPressed(void) {
    return isButtonPressed(TRIGGER_XPAD_KEY_BLACK);
}

static inline bool isWhitePressed(void) {
    return isButtonPressed(TRIGGER_XPAD_KEY_WHITE);
}

static inline bool isUpPressed(void) {
    return isButtonPressed(TRIGGER_XPAD_PAD_UP);
}

static inline bool isDownPressed(void) {
    return isButtonPressed(TRIGGER_XPAD_PAD_DOWN);
}

static inline bool isLeftPressed(void) {
    return isButtonPressed(TRIGGER_XPAD_PAD_LEFT);
}

static inline bool isRightPressed(void) {
    return isButtonPressed(TRIGGER_XPAD_PAD_RIGHT);
}

static inline bool isStartPressed(void) {
    return isStatePressed(XPAD_STATE_START);
}

static inline bool isBackPressed(void) {
    return isStatePressed(XPAD_STATE_BACK);
}

// Only on a keyboard
static inline bool isHomePressed(void) {
    return isButtonPressed(TRIGGER_XPAD_HOME);
}

static inline bool isEndPressed(void) {
    return isButtonPressed(TRIGGER_XPAD_END);
}

// A or Start
static inline bool isAcceptPressed(void) {
    return isAPressed() || isStartPressed();
}

// B or Back
static inline bool isCancelPressed(void) {
    return isBPressed() || isBackPressed();
}

// True when it gets pressed, then again at regular intervals while it's held down
static inline bool isUpPressedOrRepeated(void) {
    return isButtonPressedOrRepeated(TRIGGER_XPAD_PAD_UP);
}

static inline bool isDownPressedOrRepeated(void) {
    return isButtonPressedOrRepeated(TRIGGER_XPAD_PAD_DOWN);
}

static inline bool isStickUpPressedOrRepeated(void) {
    return isButtonPressedOrRepeated(TRIGGER_XPAD_STICK_UP);
}

static inline bool isStickDownPressedOrRepeated(void) {
    return isButtonPressedOrRepeated(TRIGGER_XPAD_STICK_DOWN);
}

// True for as long as it's held down. Once each time it gets pressed on a keyboard, with Page Up and Page Down.
static inline bool isLeftTriggerHeld(void) {
    return isButtonPressed(TRIGGER_XPAD_TRIGGER_LEFT);
}

static inline bool isRightTriggerHeld(void) {
    return isButtonPressed(TRIGGER_XPAD_TRIGGER_RIGHT);
}

// The same, only on a controller. Even if it's only pressed a little.
static inline bool isAHeld(void) {
    return XPAD_current.keys[TRIGGER_XPAD_KEY_A] != 0;
}

static inline bool isXHeld(void) {
    return XPAD_current.keys[TRIGGER_XPAD_KEY_X] != 0;
}

static inline bool isYHeld(void) {
    return XPAD_current.keys[TRIGGER_XPAD_KEY_Y] != 0;
}

static inline bool isWhiteHeld(void) {
    return XPAD_current.keys[TRIGGER_XPAD_KEY_WHITE] != 0;
}

#endif
