// SPDX-License-Identifier: GPL-2.0-or-later

#include "config.h"
#include "drivers/usb/core/usb.h"
#include "drivers/usb/sys/xpad.h"
#include "usbkey.h"
#include "xremote.h"

// This is for the Xpad
extern uint8_t xpad_button_history[7];
extern uint8_t xpad_state_history;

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
};

static const struct keyboard_mapping keyboard_states[] = {
    {0x3a, XPAD_STATE_START}, // F1
    {0x16, XPAD_STATE_START}, // S
    {0x3b,  XPAD_STATE_BACK}, // F2
    {0x29,  XPAD_STATE_BACK}, // Escape
};

static int keyboard_pressed(const struct keyboard_mapping* map, int count, uint8_t button) {
    const uint8_t key = UsbKeyBoardPeekKey();

    if (key == 0) {
        return 0;
    }

    for (int n = 0; n < count; n++) {
        if (map[n].key == key && map[n].button == button) {
            // The event has now been processed
            UsbKeyBoardConsumeKey();
            return 1;
        }
    }
    return 0;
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

static int remote_pressed(const struct remote_mapping* map, int count, uint8_t button) {
    // Only when the key is first pressed. If it's being held down, the events that follow are ignored.
    if (current_remote_key == 0 || remotekeyIsRepeat) {
        return 0;
    }
    if (getElapsedTimeSince(remoteKeyTime) > REMOTE_KEY_LIFETIME_MS) {
        current_remote_key = 0;
        return 0;
    }

    for (int n = 0; n < count; n++) {
        if (map[n].key == current_remote_key && map[n].button == button) {
            // The event has now been processed
            current_remote_key = 0;
            return 1;
        }
    }
    return 0;
}

#define STICK_THRESHOLD 20000 // Of 32767

static bool stick_held(uint8_t button) {
    return button == TRIGGER_XPAD_STICK_UP ? XPAD_current.stick_left_y > STICK_THRESHOLD : XPAD_current.stick_left_y < -STICK_THRESHOLD;
}

int risefall_xpad_BUTTON(uint8_t selected_Button) {
    // USB keyboard section
    if (keyboard_pressed(keyboard_buttons, sizeof(keyboard_buttons) / sizeof(keyboard_buttons[0]), selected_Button)) {
        return 1;
    }

    // Xbox IR remote section
    if (remote_pressed(remote_buttons, sizeof(remote_buttons) / sizeof(remote_buttons[0]), selected_Button)) {
        return 1;
    }

    // Xbox controller section
    // A, B, X, Y, Black and White buttons sub section
    if (selected_Button < 6) {
        uint8_t Button;
        Button = XPAD_current.keys[selected_Button];

        if ((Button > 0x30) && (xpad_button_history[selected_Button] == 0)) {
            // Button Rising Edge
            xpad_button_history[selected_Button] = 1;
            return 1;
        }

        if ((Button == 0x00) && (xpad_button_history[selected_Button] == 1)) {
            // Button Falling Edge
            xpad_button_history[selected_Button] = 0;
            return 0;
        }
    }

    // Directional pad sub section
    if ((selected_Button > 5) & (selected_Button < 10)) {
        uint8_t Buttonmask;

        switch (selected_Button) {
        case TRIGGER_XPAD_PAD_UP:
            Buttonmask = XPAD_PAD_UP;
            break;
        case TRIGGER_XPAD_PAD_DOWN:
            Buttonmask = XPAD_PAD_DOWN;
            break;
        case TRIGGER_XPAD_PAD_LEFT:
            Buttonmask = XPAD_PAD_LEFT;
            break;
        case TRIGGER_XPAD_PAD_RIGHT:
            Buttonmask = XPAD_PAD_RIGHT;
            break;
        }

        // Rising Edge
        if (((XPAD_current.pad & Buttonmask) != 0) & ((xpad_button_history[6] & Buttonmask) == 0)) {
            xpad_button_history[6] ^= Buttonmask; // Flip the Bit
            return 1;
        }
        // Falling Edge
        if (((XPAD_current.pad & Buttonmask) == 0) & ((xpad_button_history[6] & Buttonmask) != 0)) {
            xpad_button_history[6] ^= Buttonmask; // Flip the Bit
            return -1;
        }
    }

    // Left stick sub section, in the bits that the directional pad doesn't use
    if (selected_Button == TRIGGER_XPAD_STICK_UP || selected_Button == TRIGGER_XPAD_STICK_DOWN) {
        const uint8_t mask    = selected_Button == TRIGGER_XPAD_STICK_UP ? 0x10 : 0x20;
        const bool    wasHeld = (xpad_button_history[6] & mask) != 0;

        if (stick_held(selected_Button) == false) {
            xpad_button_history[6] &= ~mask;
        } else if (wasHeld == false) {
            xpad_button_history[6] |= mask;
            return 1;
        }
    }

    // Analog triggers sub section
    if (selected_Button == TRIGGER_XPAD_TRIGGER_RIGHT) {
        if (XPAD_current.trig_right > 200) {
            return 1;
        }
    }
    if (selected_Button == TRIGGER_XPAD_TRIGGER_LEFT) {
        if (XPAD_current.trig_left > 200) {
            return 1;
        }
    }
    return 0;
}

// Directional pad, left stick or a keyboard key mapped to the same button
static bool direction_held(uint8_t button) {
    for (int n = 0; n < sizeof(keyboard_buttons) / sizeof(keyboard_buttons[0]); n++) {
        if (keyboard_buttons[n].button == button && UsbKeyBoardIsKeyHeld(keyboard_buttons[n].key)) {
            return true;
        }
    }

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
    case TRIGGER_XPAD_STICK_DOWN:
        return stick_held(button);
    }
    return false;
}

#define REPEAT_DELAY_MS    400 // Before the first repeat
#define REPEAT_INTERVAL_MS 80  // Between the next ones
#define REPEAT_NO_BUTTON   0xff

static uint8_t  repeat_button = REPEAT_NO_BUTTON;
static uint32_t repeat_time;
static uint32_t repeat_wait;

// Same as risefall_xpad_BUTTON, but keeps returning 1 at regular intervals while a direction is held
int             repeat_xpad_BUTTON(uint8_t selected_Button) {
    if (risefall_xpad_BUTTON(selected_Button) == 1) {
        repeat_button = selected_Button;
        repeat_time   = getMS();
        repeat_wait   = REPEAT_DELAY_MS;
        return 1;
    }

    if (repeat_button != selected_Button) {
        return 0;
    }
    if (!direction_held(selected_Button)) {
        repeat_button = REPEAT_NO_BUTTON;
        return 0;
    }
    if (getElapsedTimeSince(repeat_time) < repeat_wait) {
        return 0;
    }

    repeat_time = getMS();
    repeat_wait = REPEAT_INTERVAL_MS;
    return 1;
}

// The button has to be pressed again before it repeats. Call it when changing screen.
void repeat_xpad_stop(void) {
    repeat_button = REPEAT_NO_BUTTON;
}

// Useful for Start and Back button
int risefall_xpad_STATE(uint8_t selected_Button) {
    if (keyboard_pressed(keyboard_states, sizeof(keyboard_states) / sizeof(keyboard_states[0]), selected_Button)) {
        return 1;
    }

    if (remote_pressed(remote_states, sizeof(remote_states) / sizeof(remote_states[0]), selected_Button)) {
        return 1;
    }

    if ((XPAD_current.state == selected_Button) && (xpad_state_history != selected_Button)) {
        xpad_state_history = selected_Button;
        return 1;
    }
    if (XPAD_current.state == 0) {
        xpad_state_history = 0;
    }
    return 0;
}
