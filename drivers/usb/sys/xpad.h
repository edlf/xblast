// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef _XPAD_H_
#define _XPAD_H_

#include <stdint.h>
/* XPAD data */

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

int                     risefall_xpad_BUTTON(uint8_t selected_Button);
int                     risefall_xpad_STATE(uint8_t selected_Button);
int                     repeat_xpad_BUTTON(uint8_t selected_Button);
void                    repeat_xpad_stop(void);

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

#endif
