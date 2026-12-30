// SPDX-License-Identifier: GPL-2.0-or-later

#include "Theme.h"
#include "xblast/settings/xblastSettingsDefs.h"
#include <stddef.h>

// Their position is saved in the settings, so new ones go at the end. The first one is the default.
// Purple was only for the Pre-Edition in older versions, which saved it as 1.
static const Theme themes[THEME_COUNT] = {
    // Name, background, text, dimText, title, selected, value, border, good, warning, bad
    {  "Graphite", 0xff1c1c1e, 0xfff2f2f2, 0xffa8a8ad, 0xff7cc4ff, 0xffffb340, 0xffffcf80, 0xff4a4a4e, 0xff7bd88f, 0xffff8c42, 0xffff6961},
    {    "Purple", 0xff330155, 0xffffffff, 0xffc8c8c8, 0xffd9a6ff, 0xffffef37, 0xffc8c800, 0xff506070, 0xff00ff00, 0xffff9f00, 0xffff1515},
    {      "Blue", 0xff012f53, 0xffffffff, 0xffc8c8c8, 0xff78b4eb, 0xffffef37, 0xffc8c800, 0xff506070, 0xff00ff00, 0xffff9f00, 0xffff1515},
    {     "Slate", 0xff1e293b, 0xfff1f5f9, 0xffa3b1c6, 0xffc4b5fd, 0xff38bdf8, 0xff7dd3fc, 0xff475569, 0xff4ade80, 0xfffb923c, 0xfff87171},
    {"Xbox green", 0xff0c160e, 0xffeaf5e4, 0xff9fb89b, 0xff6fe3c1, 0xff9bf00b, 0xffc5e86c, 0xff34603a, 0xff5fd35f, 0xffffb000, 0xffff6b5e},
    {      "Nord", 0xff2e3440, 0xffeceff4, 0xffb4bfd0, 0xff88c0d0, 0xffebcb8b, 0xffebcb8b, 0xff566179, 0xffa3be8c, 0xffe09a7c, 0xffe57f88},
    {   "Dracula", 0xff282a36, 0xfff8f8f2, 0xffb4b8cf, 0xff8be9fd, 0xffbd93f9, 0xffff9ad5, 0xff565a78, 0xff50fa7b, 0xffffb86c, 0xffff6e6e},
    {  "Midnight", 0xff0a0f1e, 0xffe6edf7, 0xff94a3bd, 0xff7cb7ff, 0xffffd166, 0xffffe3a3, 0xff2c3d61, 0xff5ee0a0, 0xffff9f5a, 0xffff7085},
    {   "Gruvbox", 0xff282828, 0xffebdbb2, 0xffbdae93, 0xff8ec07c, 0xfffabd2f, 0xffd8a657, 0xff665c54, 0xffb8bb26, 0xfffe8019, 0xfffb5a46},
    { "Solarized", 0xff002b36, 0xffeee8d5, 0xff9fb0b0, 0xff5aa9e6, 0xff35c2b5, 0xffd9b13b, 0xff2f5a66, 0xffa5bd2a, 0xffe8793e, 0xfff0635f},
};

const Theme* getTheme(void) {
    const uint8_t number = xblastSettings.OSsettings.theme;

    return &themes[number < THEME_COUNT ? number : 0];
}

const char* getThemeName(uint8_t number) {
    return number < THEME_COUNT ? themes[number].name : NULL;
}
