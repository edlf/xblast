// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * sortHelpers.c
 *
 *  Created on: Sep 15, 2016
 *      Author: bennyboy
 */

#include "sortHelpers.h"
#include "stdlib.h"
#include <stdint.h>

// Compares the numbers that both texts start with, and moves the texts behind them. They can have any number of digits.
static int compareNumbers(const char** a, const char** b) {
    int difference = 0;

    while (**a == '0') {
        (*a)++;
    }
    while (**b == '0') {
        (*b)++;
    }

    for (; isdigit(**a) && isdigit(**b); (*a)++, (*b)++) {
        if (difference == 0) {
            difference = **a - **b;
        }
    }
    if (isdigit(**a) || isdigit(**b)) { // The one with more digits is bigger
        return isdigit(**a) ? 1 : -1;
    }
    return difference;
}

// Symbols come first, then digits, then letters. Upper and lower case are the same.
static int getSortValue(char character) {
    const int value = (uint8_t)character;

    return isdigit(value) || isalpha(value) ? 256 + tolower(value) : value;
}

int compareFileNames(const char* a, const char* b) {
    while (*a != '\0' && *b != '\0') {
        int difference;

        if (isdigit(*a) && isdigit(*b)) {
            difference = compareNumbers(&a, &b);
        } else {
            difference = getSortValue(*a++) - getSortValue(*b++);
        }
        if (difference != 0) {
            return difference;
        }
    }
    return (*a != '\0') - (*b != '\0'); // The shorter one comes first
}

int _strncasecmp(const char* sz1, const char* sz2, int nMax) {
    while ((*sz1) && (*sz2) && nMax--) {
        if (tolower(*sz1) != tolower(*sz2)) {
            return (*sz1 - *sz2);
        }
        sz1++;
        sz2++;
    }

    if (nMax == 0) {
        return 0;
    }

    if ((tolower(*sz1)) || (tolower(*sz2))) {
        return 0;
    }
    return 0; // used up nMax
}
