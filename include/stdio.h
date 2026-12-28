// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef stdio_h
#define stdio_h

#include <stdarg.h>
#include <stddef.h>


int sprintf(char* buf, const char* fmt, ...);
int snprintf(char* buf, size_t size, const char* fmt, ...);
int vsprintf(char* buf, const char* fmt, va_list args);

#endif /* #ifndef stdio_h */
