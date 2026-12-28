// SPDX-License-Identifier: GPL-2.0-or-later

#include "lib/misc/sortHelpers.h"
#include "stdlib.h"
#include "tests.h"

static void testReading(void) {
    static const struct {
        const char* text;
        int         base;
        long        value;
        int         length; // Of the part that was read
    } numbers[] = {
        {           "0",  0,        0,  1},
        {         "123",  0,      123,  3},
        {   " \t-42abc",  0,      -42,  5},
        {          "+7", 10,        7,  2},
        {        "0x1F",  0,       31,  4},
        {       "0XfFg", 16,      255,  4},
        {          "ff", 16,      255,  2},
        {       "0b101",  0,        5,  5},
        {       "0b102",  2,        2,  4},
        {         "017",  0,       15,  3},
        {         "089",  0,        0,  1},
        {         "089", 10,       89,  3},
        {          "0x",  0,        0,  1}, // Only the zero is a number
        {        "0x10", 10,        0,  1},
        {    "12.Name=", 10,       12,  2},
        {          "zz", 36,     1295,  2},
        {  "2147483647", 10, LONG_MAX, 10},
        {  "2147483648", 10, LONG_MAX, 10},
        { "-2147483648", 10, LONG_MIN, 11},
        {"-99999999999", 10, LONG_MIN, 12},
        {            "", 10,        0,  0},
        {         "  -", 10,        0,  0},
        {        "text", 10,        0,  0},
    };
    char* end;

    startTest("Numbers: read from text");
    for (int i = 0; i < sizeof(numbers) / sizeof(numbers[0]); i++) {
        CHECK(strtol(numbers[i].text, &end, numbers[i].base) == numbers[i].value);
        CHECK(end == numbers[i].text + numbers[i].length);
    }

    CHECK(strtoul("4294967295", &end, 10) == ULONG_MAX);
    CHECK(strtoul("4294967296", &end, 10) == ULONG_MAX);
    CHECK(*end == '\0');
    CHECK(strtoul("0xFFFFFFFE", NULL, 0) == ULONG_MAX - 1);
    CHECK(strtoul("-1", NULL, 10) == ULONG_MAX);
}

static void testSorting(void) {
    startTest("Numbers: sorted by value in file names");
    CHECK(compareFileNames("game2", "game10") < 0);
    CHECK(compareFileNames("game10", "Game2") > 0);
    CHECK(compareFileNames("disc 1 part 9", "disc 1 part 12") < 0);
    CHECK(compareFileNames("file007b", "file7c") < 0);
    CHECK(compareFileNames("same1", "same1") == 0);
    CHECK(compareFileNames("a_b", "a.b") != 0);
    CHECK(compareFileNames("_z", "1") < 0);
    CHECK(compareFileNames("1", "a") < 0);
    CHECK(compareFileNames("20261228120000", "20261228120001") < 0); // Doesn't fit in 32 bits
}

void testNumbers(void) {
    testReading();
    testSorting();
}
