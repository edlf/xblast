// SPDX-License-Identifier: GPL-2.0-or-later

#include "lib/misc/sortHelpers.h"
#include "stdio.h"
#include "stdlib.h"
#include "string.h"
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

static bool isPrinted(const char* expected, const char* format, ...) {
    char    text[200];
    int     length;
    va_list args;

    memset(text, 'x', sizeof(text));
    va_start(args, format);
    length = vsprintf(text, format, args);
    va_end(args);
    return length == strlen(expected) && strcmp(text, expected) == 0;
}

static void testPrinting(void) {
    char text[8];

    startTest("Numbers: printed as text");
    CHECK(isPrinted("0 -5 2147483647 -2147483648", "%d %i %d %d", 0, -5, INT32_MAX, INT32_MIN));
    CHECK(isPrinted("4294967295 ffffffff ABCDEF", "%u %x %X", UINT32_MAX, UINT32_MAX, 0xABCDEF));
    CHECK(isPrinted("65535 -1 1f 7", "%hu %hd %hx %lu", 0x1FFFF, 0xFFFF, 0x3001F, 7UL));
    CHECK(isPrinted("   7 0007  -7 -007 12345", "%4u %04u %3d %04d %2u", 7, 7, -7, -7, 12345));
    CHECK(isPrinted("0A 000000ff 0000000000ff", "%02X %08x %012x", 10, 255, 255));
    CHECK(isPrinted("000000000 0000c000", "%09u %p", 0, (void*)0xC000));

    startTest("Numbers: text in text");
    CHECK(isPrinted("", ""));
    CHECK(isPrinted("a  b 100%", "%c%3c 100%%", 'a', 'b'));
    CHECK(isPrinted("[text] [  text] [text]", "[%s] [%6s] [%2s]", "text", "text", "text"));
    CHECK(isPrinted("[te] [  te] [tex] [] []", "[%.2s] [%4.2s] [%.*s] [%.*s] [%.s]", "text", "text", 3, "text", -1, "text", "text"));
    CHECK(isPrinted("<NULL>", "%s", NULL));
    CHECK(isPrinted("50% %q %-3d 1 %", "50% %q %-3d %d %", 1)); // Not known

    CHECK(snprintf(text, sizeof(text), "%s", "1234567") == 7 && strcmp(text, "1234567") == 0);
    CHECK(snprintf(text, sizeof(text), "%s", "123456789") == 9 && strcmp(text, "1234567") == 0);
}

void testNumbers(void) {
    testReading();
    testPrinting();
    testSorting();
}
