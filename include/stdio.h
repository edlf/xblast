// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef stdio_h
#define stdio_h

#include <stdarg.h>
#include <stddef.h>

// With "format" the compiler checks that the values fit the text. The numbers: which argument is the text, and which one is
// the first value (0 if they are in a list).
int sprintf(char* buf, const char* fmt, ...) __attribute__((format(printf, 2, 3)));
int snprintf(char* buf, size_t size, const char* fmt, ...) __attribute__((format(printf, 3, 4)));
int vsprintf(char* buf, const char* fmt, va_list args) __attribute__((format(printf, 2, 0)));

#endif /* #ifndef stdio_h */
