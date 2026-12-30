// SPDX-License-Identifier: GPL-2.0-or-later

// Reads numbers from text, as described by the C standard.
// Base 0 finds the base from the start of the number: "0x" is hexadecimal, "0b" binary, "0" octal.

#include "stdlib.h"
#include <stdbool.h>

#define NO_DIGIT INT_MAX

typedef struct {
    unsigned long value; // Without the sign
    bool          isNegative;
    bool          isTooBig;
} ParsedNumber;

static int digitValue(const char character) {
    if (isdigit(character)) {
        return character - '0';
    }
    if (isalpha(character)) {
        return tolower(character) - 'a' + 10;
    }
    return NO_DIGIT;
}

// The prefix only counts when a digit comes after it
static bool hasPrefix(const char* text, const char letter, const int base) {
    return text[0] == '0' && tolower(text[1]) == letter && digitValue(text[2]) < base;
}

// end: first character after the number, or the start of the text if there is no number
static ParsedNumber parseNumber(const char* text, char** end, int base) {
    ParsedNumber number    = {0, false, false};
    const char*  numberEnd = text;

    while (isspace(*text)) {
        text++;
    }

    if (*text == '-' || *text == '+') {
        number.isNegative = *text == '-';
        text++;
    }

    if ((base == 0 || base == 16) && hasPrefix(text, 'x', 16)) {
        base = 16;
        text += 2;
    } else if ((base == 0 || base == 2) && hasPrefix(text, 'b', 2)) {
        base = 2;
        text += 2;
    } else if (base == 0) {
        base = *text == '0' ? 8 : 10;
    }

    for (int digit = digitValue(*text); digit < base; digit = digitValue(*text)) {
        if (number.value > (ULONG_MAX - digit) / base) {
            number.isTooBig = true;
        } else {
            number.value = number.value * base + digit;
        }
        text++;
        numberEnd = text;
    }

    if (end != NULL) {
        *end = (char*)numberEnd;
    }
    return number;
}

// Numbers that don't fit become the closest one that does
long strtol(const char* text, char** end, int base) {
    const ParsedNumber number = parseNumber(text, end, base);

    if (number.isNegative) {
        const bool fits = number.isTooBig == false && number.value <= -(unsigned long)LONG_MIN;
        return fits ? (long)-number.value : LONG_MIN;
    }

    const bool fits = number.isTooBig == false && number.value <= LONG_MAX;
    return fits ? (long)number.value : LONG_MAX;
}

unsigned long strtoul(const char* text, char** end, int base) {
    const ParsedNumber number = parseNumber(text, end, base);

    if (number.isTooBig) {
        return ULONG_MAX;
    }
    return number.isNegative ? -number.value : number.value;
}
