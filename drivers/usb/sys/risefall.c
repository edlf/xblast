// SPDX-License-Identifier: GPL-2.0-or-later

#include "drivers/usb/core/usb.h"
#include "drivers/usb/sys/xpad.h"
#include "drivers/video/ScreenSaver.h"
#include "usbkey.h"
#include "xremote.h"

#define ARRAY_LENGTH(array) (sizeof(array) / sizeof((array)[0]))

// This is for the Keyboard. A key can be listed for more than one button, the
// first button to be polled gets it.
struct keyboard_mapping {
    uint8_t key; // HID usage
    uint8_t button;
};

static const struct keyboard_mapping keyboard_buttons[] = {
    {0x28,         TRIGGER_XPAD_KEY_A}, // Enter
    {0x58,         TRIGGER_XPAD_KEY_A}, // Keypad Enter
    {0x04,         TRIGGER_XPAD_KEY_A}, // A
    {0x29,         TRIGGER_XPAD_KEY_B}, // Escape
    {0x2a,         TRIGGER_XPAD_KEY_B}, // Backspace
    {0x05,         TRIGGER_XPAD_KEY_B}, // B
    {0x1b,         TRIGGER_XPAD_KEY_X}, // X
    {0x2c,         TRIGGER_XPAD_KEY_X}, // Space
    {0x1c,         TRIGGER_XPAD_KEY_Y}, // Y
    {0x2b,         TRIGGER_XPAD_KEY_Y}, // Tab
    {0x0e,     TRIGGER_XPAD_KEY_BLACK}, // K
    {0x1a,     TRIGGER_XPAD_KEY_WHITE}, // W
    {0x52,        TRIGGER_XPAD_PAD_UP}, // Arrows
    {0x51,      TRIGGER_XPAD_PAD_DOWN},
    {0x50,      TRIGGER_XPAD_PAD_LEFT},
    {0x4f,     TRIGGER_XPAD_PAD_RIGHT},
    {0x4b, TRIGGER_XPAD_TRIGGER_RIGHT}, // Page Up
    {0x4e,  TRIGGER_XPAD_TRIGGER_LEFT}, // Page Down
    {0x4b,      TRIGGER_XPAD_STICK_UP},
    {0x4e,    TRIGGER_XPAD_STICK_DOWN},
    {0x4a,          TRIGGER_XPAD_HOME},
    {0x4d,           TRIGGER_XPAD_END},
};

static const struct keyboard_mapping keyboard_states[] = {
    {0x3a, XPAD_STATE_START}, // F1
    {0x16, XPAD_STATE_START}, // S
    {0x3b,  XPAD_STATE_BACK}, // F2
    {0x29,  XPAD_STATE_BACK}, // Escape
};

static bool keyboard_pressed(const struct keyboard_mapping* map, int count, uint8_t button) {
    const uint8_t key = UsbKeyBoardPeekKey();

    if (key == 0) {
        return false;
    }

    for (int n = 0; n < count; n++) {
        if (map[n].key == key && map[n].button == button) {
            // The event has now been processed
            UsbKeyBoardConsumeKey();
            return true;
        }
    }
    return false;
}

// This is for the DVD remote
struct remote_mapping {
    uint16_t key;
    uint8_t  button;
};

static const struct remote_mapping remote_buttons[] = {
    {RC_KEY_SELECT,     TRIGGER_XPAD_KEY_A},
    {  RC_KEY_BACK,     TRIGGER_XPAD_KEY_B},
    {  RC_KEY_INFO,     TRIGGER_XPAD_KEY_X},
    {    RC_KEY_UP,    TRIGGER_XPAD_PAD_UP},
    {  RC_KEY_DOWN,  TRIGGER_XPAD_PAD_DOWN},
    {  RC_KEY_LEFT,  TRIGGER_XPAD_PAD_LEFT},
    { RC_KEY_RIGHT, TRIGGER_XPAD_PAD_RIGHT},
};

static const struct remote_mapping remote_states[] = {
    {RC_KEY_PLAY, XPAD_STATE_START},
    {RC_KEY_BACK,  XPAD_STATE_BACK},
};

// Same as for the keyboard: a key that nothing asked for is dropped, it could confirm the next dialog otherwise.
#define REMOTE_KEY_LIFETIME_MS 500

static bool remote_pressed(const struct remote_mapping* map, int count, uint8_t button) {
    // Only when the key is first pressed. If it's being held down, the events that follow are ignored.
    if (current_remote_key == 0 || remotekeyIsRepeat) {
        return false;
    }
    if (getElapsedTimeSince(remoteKeyTime) > REMOTE_KEY_LIFETIME_MS) {
        current_remote_key = 0;
        return false;
    }

    for (int n = 0; n < count; n++) {
        if (map[n].key == current_remote_key && map[n].button == button) {
            // The event has now been processed
            current_remote_key = 0;
            return true;
        }
    }
    return false;
}

// This is for the controllers
#define STICK_THRESHOLD   20000 // Of 32767
#define TRIGGER_THRESHOLD 200   // Of 255
#define KEY_THRESHOLD     0x30  // Of 255, it has to be released completely before it can be pressed again

static bool    was_pressed[TRIGGER_XPAD_STICK_DOWN + 1]; // For each of the buttons
static uint8_t last_state;

static bool    is_direction_held(uint8_t button) {
    switch (button) {
    case TRIGGER_XPAD_PAD_UP:
        return (XPAD_current.pad & XPAD_PAD_UP) != 0;
    case TRIGGER_XPAD_PAD_DOWN:
        return (XPAD_current.pad & XPAD_PAD_DOWN) != 0;
    case TRIGGER_XPAD_PAD_LEFT:
        return (XPAD_current.pad & XPAD_PAD_LEFT) != 0;
    case TRIGGER_XPAD_PAD_RIGHT:
        return (XPAD_current.pad & XPAD_PAD_RIGHT) != 0;
    case TRIGGER_XPAD_STICK_UP:
        return XPAD_current.stick_left_y > STICK_THRESHOLD;
    case TRIGGER_XPAD_STICK_DOWN:
        return XPAD_current.stick_left_y < -STICK_THRESHOLD;
    }
    return false;
}

static bool is_trigger(uint8_t button) {
    return button == TRIGGER_XPAD_TRIGGER_LEFT || button == TRIGGER_XPAD_TRIGGER_RIGHT;
}

static bool is_controller_button_held(uint8_t button) {
    if (button <= TRIGGER_XPAD_KEY_WHITE) {
        return XPAD_current.keys[button] > KEY_THRESHOLD;
    }
    if (is_trigger(button)) {
        return (button == TRIGGER_XPAD_TRIGGER_LEFT ? XPAD_current.trig_left : XPAD_current.trig_right) > TRIGGER_THRESHOLD;
    }
    return is_direction_held(button);
}

static bool is_controller_button_released(uint8_t button) {
    if (button <= TRIGGER_XPAD_KEY_WHITE) {
        return XPAD_current.keys[button] == 0;
    }
    return is_controller_button_held(button) == false;
}

static bool controller_pressed(uint8_t button) {
    if (button >= ARRAY_LENGTH(was_pressed)) {
        return false;
    }

    if (is_controller_button_released(button)) {
        was_pressed[button] = false;
    } else if (is_controller_button_held(button) && was_pressed[button] == false) {
        was_pressed[button] = is_trigger(button) == false; // These are true for as long as they're held
        return true;
    }
    return false;
}

void forgetPressedButtons(void) {
    memset(was_pressed, 0, sizeof(was_pressed));
    last_state = 0;
}

// The menus don't get what's pressed while the screen saver is shown, see ScreenSaver.c
bool isButtonPressed(uint8_t button) {
    if (isScreenSaverShown()) {
        return false;
    }
    return keyboard_pressed(keyboard_buttons, ARRAY_LENGTH(keyboard_buttons), button) ||
           remote_pressed(remote_buttons, ARRAY_LENGTH(remote_buttons), button) ||
           controller_pressed(button);
}

bool isStatePressed(uint8_t state) {
    if (isScreenSaverShown()) {
        return false;
    }
    if (keyboard_pressed(keyboard_states, ARRAY_LENGTH(keyboard_states), state) ||
        remote_pressed(remote_states, ARRAY_LENGTH(remote_states), state)) {
        return true;
    }

    if (XPAD_current.state == 0) {
        last_state = 0;
    } else if (XPAD_current.state == state && last_state != state) {
        last_state = state;
        return true;
    }
    return false;
}

#define REPEAT_DELAY_MS    400 // Before the first repeat
#define REPEAT_INTERVAL_MS 80  // Between the next ones
#define REPEAT_NO_BUTTON   0xff

static uint8_t  repeat_button = REPEAT_NO_BUTTON;
static uint32_t repeat_time;
static uint32_t repeat_wait;

// With the controller, or a keyboard key for the same button
static bool     is_button_held(uint8_t button) {
    for (int n = 0; n < ARRAY_LENGTH(keyboard_buttons); n++) {
        if (keyboard_buttons[n].button == button && UsbKeyBoardIsKeyHeld(keyboard_buttons[n].key)) {
            return true;
        }
    }
    return is_direction_held(button);
}

bool isButtonPressedOrRepeated(uint8_t button) {
    if (isButtonPressed(button)) {
        repeat_button = button;
        repeat_time   = getMS();
        repeat_wait   = REPEAT_DELAY_MS;
        return true;
    }

    if (repeat_button != button) {
        return false;
    }
    if (is_button_held(button) == false) {
        repeat_button = REPEAT_NO_BUTTON;
        return false;
    }
    if (getElapsedTimeSince(repeat_time) < repeat_wait) {
        return false;
    }

    repeat_time = getMS();
    repeat_wait = REPEAT_INTERVAL_MS;
    return true;
}

bool isButtonRepeated(void) {
    return repeat_wait == REPEAT_INTERVAL_MS;
}

void stopButtonRepeat(void) {
    repeat_button = REPEAT_NO_BUTTON;
}

static bool is_stick_moved(int16_t position) {
    return position > STICK_THRESHOLD || position < -STICK_THRESHOLD;
}

bool isAnythingPressed(void) {
    for (uint8_t button = 0; button < ARRAY_LENGTH(was_pressed); button++) {
        if (is_controller_button_held(button)) {
            return true;
        }
    }
    return XPAD_current.state != 0 || is_stick_moved(XPAD_current.stick_left_x) || is_stick_moved(XPAD_current.stick_right_x) ||
           is_stick_moved(XPAD_current.stick_right_y) || UsbKeyBoardWasUsed() || getElapsedTimeSince(remoteKeyTime) <= REMOTE_KEY_LIFETIME_MS;
}

void ignorePressedButtons(void) {
    for (uint8_t button = 0; button < ARRAY_LENGTH(was_pressed); button++) {
        was_pressed[button] = is_controller_button_released(button) == false;
    }
    last_state         = XPAD_current.state;
    current_remote_key = 0;
    UsbKeyBoardConsumeKey();
    stopButtonRepeat();
}
