// SPDX-License-Identifier: GPL-2.0-only

// Started from linux/lib/vsprintf.c, Copyright (C) 1991, 1992 Linus Torvalds
// Written by Lars Wirzenius & Linus Torvalds
//
// Only knows what XBlast OS and lwIP use:
//   %d %i    number, can be negative
//   %u       number
//   %x %X    hexadecimal number, small or capital letters
//   %p       address
//   %c %s    character, string
//   %%       %
// After the % there can be a width: "%4u" has spaces in front, "%04u" has zeros. "%.20s" prints 20 characters at most,
// "%.*s" takes this number from the arguments. h (16 bits) and l can be in front of the letter of a number.

#include "stdio.h"
#include "stdlib.h"
#include "string.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MAX_DIGITS 10 // Of a 32-bit number

typedef struct {
    bool fillWithZeros; // Up to the width, instead of spaces
    int  width;         // The result has at least this many characters
    int  maxLength;     // Of a string
    char letter;
} Format;

static int readNumber(const char** text) {
    int number = 0;

    while (isdigit(**text)) {
        number = number * 10 + **text - '0';
        (*text)++;
    }
    return number;
}

// The next three return where the next character goes

static char* addFilling(char* out, char character, int count) {
    for (int i = 0; i < count; i++) {
        *out++ = character;
    }
    return out;
}

static char* addString(char* out, const Format* format, const char* text) {
    int length = 0;

    if (text == NULL) {
        text = "<NULL>";
    }
    while (length < format->maxLength && text[length] != '\0') {
        length++;
    }

    out = addFilling(out, ' ', format->width - length);
    memcpy(out, text, length);
    return out + length;
}

static char* addNumber(char* out, const Format* format, uint32_t number, uint32_t base, bool isNegative) {
    const char* digits = format->letter == 'X' ? "0123456789ABCDEF" : "0123456789abcdef";
    char        text[MAX_DIGITS];
    int         length = 0;
    int         missing;

    // The last digit comes first
    do {
        text[length++] = digits[number % base];
        number /= base;
    } while (number != 0);

    missing = format->width - length;
    if (isNegative) {
        missing--;
    }

    if (format->fillWithZeros == false) {
        out = addFilling(out, ' ', missing);
    }
    if (isNegative) {
        *out++ = '-';
    }
    if (format->fillWithZeros) {
        out = addFilling(out, '0', missing);
    }
    while (length > 0) {
        *out++ = text[--length];
    }
    return out;
}

int vsprintf(char* buf, const char* fmt, va_list args) {
    char* out = buf;

    while (*fmt != '\0') {
        const char* start   = fmt;
        Format      format  = {.maxLength = INT32_MAX};
        bool        is16Bit = false;

        if (*fmt != '%') {
            *out++ = *fmt++;
            continue;
        }
        fmt++;

        format.fillWithZeros = *fmt == '0';
        format.width         = readNumber(&fmt);
        if (fmt[0] == '.' && fmt[1] == '*') {
            format.maxLength = va_arg(args, int);
            fmt += 2;
        } else if (*fmt == '.') {
            fmt++;
            format.maxLength = readNumber(&fmt);
        }
        if (*fmt == 'h') {
            is16Bit = true;
            fmt++;
        } else if (*fmt == 'l') { // The same size as without it
            fmt++;
        }

        format.letter = *fmt++;
        switch (format.letter) {
        case 'd':
        case 'i': {
            int32_t number = va_arg(args, int32_t);

            if (is16Bit) {
                number = (int16_t)number;
            }
            if (number < 0) {
                out = addNumber(out, &format, 0 - (uint32_t)number, 10, true);
            } else {
                out = addNumber(out, &format, number, 10, false);
            }
            break;
        }
        case 'u':
        case 'x':
        case 'X': {
            uint32_t number = va_arg(args, uint32_t);

            if (is16Bit) {
                number = (uint16_t)number;
            }
            out = addNumber(out, &format, number, format.letter == 'u' ? 10 : 16, false);
            break;
        }
        case 'p':
            format.fillWithZeros = true;
            format.width         = 8;
            out                  = addNumber(out, &format, (uint32_t)va_arg(args, void*), 16, false);
            break;
        case 'c':
            out    = addFilling(out, ' ', format.width - 1);
            *out++ = (char)va_arg(args, int);
            break;
        case 's':
            out = addString(out, &format, va_arg(args, const char*));
            break;
        case '%':
            *out++ = '%';
            break;
        default: // Not known, so it's shown as it is
            *out++ = '%';
            fmt    = start + 1;
            break;
        }
    }
    *out = '\0';
    return out - buf;
}

int sprintf(char* buf, const char* fmt, ...) {
    va_list args;
    int     i;

    va_start(args, fmt);
    i = vsprintf(buf, fmt, args);
    va_end(args);
    return i;
}

// There is no vsnprintf: the whole string is made in a buffer of 512 characters first.
// The longest one made so far has two USB string descriptors (126 characters each at
// most) and a couple of numbers.
int snprintf(char* buf, size_t size, const char* fmt, ...) {
    va_list args;
    int     i;
    size_t  length;
    char    temp[512];

    va_start(args, fmt);
    i = vsprintf(temp, fmt, args);
    va_end(args);
    if (size) {
        length = (size_t)i < size ? (size_t)i : size - 1;
        memcpy(buf, temp, length);
        buf[length] = 0;
    }
    return i;
}
