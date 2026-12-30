// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef _THEME_H_
#define _THEME_H_

#include <stdint.h>

// The colors of the menus: 0xff, then red, green and blue
typedef struct {
    const char* name;
    uint32_t    background;
    uint32_t    text;
    uint32_t    dimText; // Labels, help, and the moving part of scroll bars
    uint32_t    title;
    uint32_t    selected;
    uint32_t    value;  // Next to a label
    uint32_t    border; // Around lists, and the track of scroll bars
    uint32_t    good;
    uint32_t    warning;
    uint32_t    bad; // Errors, and questions before something is lost
} Theme;

#define THEME_COUNT 10

// The one of the settings
const Theme* getTheme(void);

// NULL if it doesn't exist
const char*  getThemeName(uint8_t number);

#endif // _THEME_H_
