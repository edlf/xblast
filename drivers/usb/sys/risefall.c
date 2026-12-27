#include "../usb_wrapper.h"
#include "config.h"
#include "xremote.h"
#include "usbkey.h"

// This is for the Xpad
extern unsigned char xpad_button_history[7];
extern unsigned char xpad_state_history;

// This is for the Keyboard. A key can be listed for more than one button, the
// first button to be polled gets it.
struct keyboard_mapping {
    unsigned char key; // HID usage
    unsigned char button;
};

static const struct keyboard_mapping keyboard_buttons[] = {
    {0x28, TRIGGER_XPAD_KEY_A},         // Enter
    {0x58, TRIGGER_XPAD_KEY_A},         // Keypad Enter
    {0x04, TRIGGER_XPAD_KEY_A},         // A
    {0x29, TRIGGER_XPAD_KEY_B},         // Escape
    {0x2a, TRIGGER_XPAD_KEY_B},         // Backspace
    {0x05, TRIGGER_XPAD_KEY_B},         // B
    {0x1b, TRIGGER_XPAD_KEY_X},         // X
    {0x2c, TRIGGER_XPAD_KEY_X},         // Space
    {0x1c, TRIGGER_XPAD_KEY_Y},         // Y
    {0x2b, TRIGGER_XPAD_KEY_Y},         // Tab
    {0x0e, TRIGGER_XPAD_KEY_BLACK},     // K
    {0x1a, TRIGGER_XPAD_KEY_WHITE},     // W
    {0x52, TRIGGER_XPAD_PAD_UP},        // Arrows
    {0x51, TRIGGER_XPAD_PAD_DOWN},
    {0x50, TRIGGER_XPAD_PAD_LEFT},
    {0x4f, TRIGGER_XPAD_PAD_RIGHT},
    {0x4b, TRIGGER_XPAD_TRIGGER_RIGHT}, // Page Up
    {0x4e, TRIGGER_XPAD_TRIGGER_LEFT},  // Page Down
};

static const struct keyboard_mapping keyboard_states[] = {
    {0x3a, XPAD_STATE_START},           // F1
    {0x16, XPAD_STATE_START},           // S
    {0x3b, XPAD_STATE_BACK},            // F2
    {0x29, XPAD_STATE_BACK},            // Escape
};

static int keyboard_pressed(const struct keyboard_mapping *map, int count, unsigned char button) {
    const unsigned char key = UsbKeyBoardPeekKey();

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

int risefall_xpad_BUTTON(unsigned char selected_Button) {
    // USB keyboard section
    if (keyboard_pressed(keyboard_buttons, sizeof(keyboard_buttons) / sizeof(keyboard_buttons[0]), selected_Button)) {
        return 1;
    }

    // Xbox IR remote section
    int match=0;
    if (!remotekeyIsRepeat) {
        /* We only grab the key event when the button is first pressed.
         * If it's being held down, we ignore the multiple events this
         * generates */
        switch (selected_Button) {
            case TRIGGER_XPAD_KEY_A:
                if (current_remote_key == RC_KEY_SELECT) match=1;
                break;
            case TRIGGER_XPAD_PAD_UP:
                if (current_remote_key == RC_KEY_UP) match=1;
                break;
            case TRIGGER_XPAD_PAD_DOWN:
                if (current_remote_key == RC_KEY_DOWN) match=1;
                break;
            case TRIGGER_XPAD_PAD_LEFT:
                if (current_remote_key == RC_KEY_LEFT) match=1;
                break;
            case TRIGGER_XPAD_PAD_RIGHT:
                if (current_remote_key == RC_KEY_RIGHT) match=1;
                break;
            // case TRIGGER_XPAD_KEY_BACK:
            //     if (current_remote_key == RC_KEY_BACK) match=1;
            //     break;
        }
        if (match) {
            //A match occurred, so the event has now been processed
            //Clear it, and return success
            current_remote_key=0;
            remotekeyIsRepeat=0;
            return 1;
        }
    }

    // Xbox controller section
    // A, B, X, Y, Black and White buttons sub section
    if (selected_Button < 6) {
        unsigned char Button;
        Button = XPAD_current[0].keys[selected_Button];

        if ((Button>0x30)&&(xpad_button_history[selected_Button]==0)) {
            // Button Rising Edge
            xpad_button_history[selected_Button] = 1;
            return 1;
        }

        if ((Button==0x00)&&(xpad_button_history[selected_Button]==1)) {
            // Button Falling Edge
            xpad_button_history[selected_Button] = 0;
            return 0;
        }
    }

    // Directional pad sub section
     if ((selected_Button > 5) & (selected_Button < 10) ) {
        unsigned char Buttonmask;

        switch (selected_Button) {
            case TRIGGER_XPAD_PAD_UP :
                   Buttonmask = XPAD_PAD_UP;
                   break;
            case TRIGGER_XPAD_PAD_DOWN :
                   Buttonmask = XPAD_PAD_DOWN;
                   break;
            case TRIGGER_XPAD_PAD_LEFT :
                   Buttonmask = XPAD_PAD_LEFT;
                   break;
            case TRIGGER_XPAD_PAD_RIGHT :
                   Buttonmask = XPAD_PAD_RIGHT;
                   break;
        }

        // Rising Edge
        if (((XPAD_current[0].pad&Buttonmask) != 0) & ((xpad_button_history[6]&Buttonmask) == 0)) {
            xpad_button_history[6] ^= Buttonmask;  // Flip the Bit
            return 1;
        }
        // Falling Edge
        if (((XPAD_current[0].pad&Buttonmask) == 0) & ((xpad_button_history[6]&Buttonmask) != 0)) {
            xpad_button_history[6] ^= Buttonmask;  // Flip the Bit
            return -1;
         }
    }

    // Analog triggers sub section
    if(selected_Button == TRIGGER_XPAD_TRIGGER_RIGHT) {
        if(XPAD_current[0].trig_right > 200){
            return 1;
        }
    }
    if(selected_Button == TRIGGER_XPAD_TRIGGER_LEFT) {
        if(XPAD_current[0].trig_left > 200){
            return 1;
        }
    }
    return 0;
}

// Directional pad or a keyboard key mapped to the same button
static bool direction_held(unsigned char button) {
    for (int n = 0; n < sizeof(keyboard_buttons) / sizeof(keyboard_buttons[0]); n++) {
        if (keyboard_buttons[n].button == button && UsbKeyBoardIsKeyHeld(keyboard_buttons[n].key)) {
            return true;
        }
    }

    switch (button) {
        case TRIGGER_XPAD_PAD_UP:
            return (XPAD_current[0].pad & XPAD_PAD_UP) != 0;
        case TRIGGER_XPAD_PAD_DOWN:
            return (XPAD_current[0].pad & XPAD_PAD_DOWN) != 0;
        case TRIGGER_XPAD_PAD_LEFT:
            return (XPAD_current[0].pad & XPAD_PAD_LEFT) != 0;
        case TRIGGER_XPAD_PAD_RIGHT:
            return (XPAD_current[0].pad & XPAD_PAD_RIGHT) != 0;
    }
    return false;
}

#define REPEAT_DELAY_MS    400 // Before the first repeat
#define REPEAT_INTERVAL_MS 80  // Between the next ones
#define REPEAT_NO_BUTTON   0xff

static unsigned char repeat_button = REPEAT_NO_BUTTON;
static unsigned int repeat_time;
static unsigned int repeat_wait;

// Same as risefall_xpad_BUTTON, but keeps returning 1 at regular intervals while a direction is held
int repeat_xpad_BUTTON(unsigned char selected_Button) {
    if (risefall_xpad_BUTTON(selected_Button) == 1) {
        repeat_button = selected_Button;
        repeat_time = getMS();
        repeat_wait = REPEAT_DELAY_MS;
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
int risefall_xpad_STATE(unsigned char selected_Button) {
    if (keyboard_pressed(keyboard_states, sizeof(keyboard_states) / sizeof(keyboard_states[0]), selected_Button)) {
        return 1;
    }

    if((XPAD_current[0].state == selected_Button) && (xpad_state_history != selected_Button)){
        xpad_state_history = selected_Button;
        return 1;
    }
    if(XPAD_current[0].state == 0){
        xpad_state_history = 0;
    }
    return 0;
}
