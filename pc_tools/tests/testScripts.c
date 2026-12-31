// SPDX-License-Identifier: GPL-2.0-or-later

#include "damage.h"
#include "string.h"
#include "tests.h"
#include "xblast/scriptEngine/functionsAccessor.h"
#include "xblast/scriptEngine/xblastScriptEngine.h"
#include <stdlib.h>

// The one of the script engine. runScript() only remembers the script, for the other tests.
void        __real_runScript(const uint8_t* file, uint32_t fileSize, int paramCount, const int* param);

static char waits[500]; // Value of each WAIT that was run, and text of each LCDW
static int  linesLeft;

bool        waitFunction(int ms) {
    char text[20];

    sprintf(text, "%d ", ms);
    if (strlen(waits) + strlen(text) < sizeof(waits)) {
        strcpy(&waits[strlen(waits)], text);
    }
    return true;
}

bool lcdPrintFunction(uint8_t line, const char* text, uint8_t stringLength) {
    if (strlen(waits) + strlen(text) + 3 < sizeof(waits)) {
        sprintf(&waits[strlen(waits)], "[%s] ", text);
    }
    return true;
}

bool gpiFunction(uint8_t port) {
    return port % 2;
}

bool gpoFunction(uint8_t port, uint8_t value) {
    return true;
}

bool bootFunction(FlashBank bank) {
    return true;
}

bool fanFunction(uint8_t value) {
    return true;
}

bool ledFunction(const char* value) {
    return strlen(value) == 4;
}

bool lcdClearLineFunction(uint8_t line) {
    return true;
}

bool lcdResetFunction(void) {
    return true;
}

bool lcdBacklightFunction(uint8_t value) {
    return true;
}

bool lcdPowerFunction(uint8_t value) {
    return true;
}

uint8_t SPIRead(void) {
    return 5;
}

bool SPIWrite(uint8_t data) {
    return true;
}

uint8_t XPADRead(int xpadVariable) {
    return xpadVariable % 2;
}

// Called for each line. Stops scripts that never end.
bool emergencyEscape(void) {
    return linesLeft-- <= 0;
}

static bool isResult(const char* script, const char* expected) {
    uint32_t size   = strlen(script);
    uint8_t* buffer = malloc(size);
    bool     same;

    memcpy(buffer, script, size);
    waits[0]  = '\0';
    linesLeft = 1000;
    size      = trimScript(&buffer, size);
    __real_runScript(buffer, size, 0, NULL);
    free(buffer);

    same = strcmp(waits, expected) == 0;
    if (same == false) {
        print("  Got \"%s\" instead of \"%s\"\n", waits, expected);
    }
    return same;
}

static void testMath(void) {
    startTest("Scripts: calculations");
    CHECK(isResult("VAR a = 10\n VAR b = 3\n a = a - b\n WAIT(a)", "7 "));
    CHECK(isResult("VAR a\n VAR b = 3\n a = b - 10\n WAIT(a)\n a = 10 - b\n WAIT(a)\n a = 10 - 4\n WAIT(a)", "-7 7 6 "));
    CHECK(isResult("VAR a\n VAR b = 3\n a = b / 2\n WAIT(a)\n a = 100 / b\n WAIT(a)\n a = 100 / 7\n WAIT(a)", "1 33 14 "));
    CHECK(isResult("VAR a\n VAR b = 3\n a = b % 2\n WAIT(a)\n a = 100 % b\n WAIT(a)", "1 1 "));
    CHECK(isResult("VAR a\n VAR b = 3\n a = b + 2\n WAIT(a)\n a = 2 * b\n WAIT(a)\n a = 1 << b\n WAIT(a)\n a = 0x20 >> b\n WAIT(a)", "5 6 8 4 "));
    // Only the lower 32 bits are left
    CHECK(isResult("VAR a = 0x7FFFFFFF\n a = a + 1\n WAIT(a)\n a = a - 1\n WAIT(a)\n a = a * 2\n WAIT(a)", "-2147483648 2147483647 -2 "));
    CHECK(isResult("VAR a = 1\n a = a << 33\n WAIT(a)\n a = 8 >> 33\n WAIT(a)\n a = 1 << -1\n WAIT(a)", "2 4 -2147483648 "));
    // A division by zero would hang the console
    CHECK(isResult("VAR a\n VAR b\n WAIT(1)\n a = 100 / b\n WAIT(2)", "1 "));
    CHECK(isResult("VAR a\n VAR b\n a = 0 / 5\n WAIT(a)", "0 "));
    // Same for this one
    CHECK(isResult("VAR a\n WAIT(1)\n a = -0x80000000 / -1\n WAIT(2)", "1 "));
    CHECK(isResult("VAR a\n WAIT(1)\n a = -0x80000000 % -1\n WAIT(2)", "1 "));
}

static void testNegativeNumbers(void) {
    startTest("Scripts: negative numbers");
    CHECK(isResult("VAR a = -5\n WAIT(a)\n a = -0x10\n WAIT(a)\n WAIT(-1)", "-5 -16 -1 "));
    CHECK(isResult("VAR a = 5\n a = a - -5\n WAIT(a)\n a = -3 + a\n WAIT(a)\n a = a-3\n WAIT(a)", "10 7 4 "));
    CHECK(isResult("VAR a = -5\n IF(a == -5)\n WAIT(1)\n ENDIF\n IF(a > -5)\n WAIT(2)\n ENDIF\n IF(-6 < a)\n WAIT(3)\n ENDIF", "1 3 "));
}

static void testConditions(void) {
    static const char nested[] = "IF(a == 1)\n IF(b == 1)\n WAIT(1)\n ENDIF\n WAIT(2)\n ELSE\n WAIT(3)\n ENDIF\n WAIT(4)";
    char              script[200];

    startTest("Scripts: IF, ELSE and GOTO");
    sprintf(script, "VAR a = 1\n VAR b = 1\n %s", nested);
    CHECK(isResult(script, "1 2 4 "));
    sprintf(script, "VAR a = 1\n VAR b = 0\n %s", nested);
    CHECK(isResult(script, "2 4 "));
    sprintf(script, "VAR a = 0\n VAR b = 1\n %s", nested);
    CHECK(isResult(script, "3 4 "));

    CHECK(isResult("IF(1 == 2)\n WAIT(1)\n ELSE\n IF(1 == 2)\n WAIT(2)\n ELSE\n WAIT(3)\n ENDIF\n ENDIF", "3 "));
    CHECK(isResult("IF(1 == 1)\n IF(1 == 2)\n WAIT(1)\n ELSE\n WAIT(2)\n ENDIF\n ELSE\n WAIT(3)\n ENDIF", "2 "));
    CHECK(isResult("VAR a\n $loop\n a = a + 1\n WAIT(a)\n IF(a < 3)\n GOTO loop\n ENDIF\n END\n WAIT(9)", "1 2 3 "));

    // Not started at all
    CHECK(isResult("WAIT(1)\n ELSE\n ENDIF", ""));
    CHECK(isResult("WAIT(1)\n IF(1 == 1)\n ENDIF\n ELSE", ""));
}

static void testTexts(void) {
    startTest("Scripts: texts");
    // Nothing after the "
    CHECK(isResult("WAIT(1)\n LCDW(0, \"\n WAIT(2)", "1 [] 2 "));
    CHECK(isResult("WAIT(1)\n LCDW(0, \"\")\n LCDW(0, \"a b\")", "1 [] [a b] "));
    CHECK(isResult("LCDW(0, \"Bank #1\") # Comment\n WAIT(2)", "[Bank #1] 2 "));
    // An IF without ENDIF that isn't true stops the script
    CHECK(isResult("WAIT(1)\n IF(1 == 2)\n WAIT(2)", "1 "));
}

static void testUnknownNames(void) {
    static const char* const lines[] = {
        "VAR b = typo", "a = typo", "a = a + typo", "a = typo + 1", "typo = a", "typo(1)", "typo",
        "WAIT(typo)", "GPO(typo, 1)", "GPO(1, typo)", "a = GPI(typo)", "a = XPAD(typo)", "LCDW(typo, \"text\")", "LCDW(0, \"text\", typo)",
        "IF(typo == 5)\n ENDIF", "IF(5 == typo)\n ENDIF", "IF(5 !== 4)\n ENDIF",
        // Not a value either
        "VAR b = \"5\"", "a = \"5\"", "WAIT(\"5\")", "IF(\"5\" == 5)\n ENDIF", "\"5\""};
    char script[200];

    startTest("Scripts: stop at an unknown name");
    for (int i = 0; i < sizeof(lines) / sizeof(lines[0]); i++) {
        sprintf(script, "VAR a = 5\n WAIT(a)\n %s\n WAIT(9)", lines[i]);
        CHECK(isResult(script, "5 "));
    }

    // Not reached, or a name that doesn't have to exist
    CHECK(isResult("IF(1 == 2)\n WAIT(typo)\n ENDIF\n WAIT(1)", "1 "));
    CHECK(isResult("VAR a = 1\n LCDW(0, text)\n GOTO there\n WAIT(2)\n $there\n WAIT(a)", "[text] 1 "));
    // The line of this variable isn't run
    CHECK(isResult("IF(1 == 2)\n VAR a = 1\n ENDIF\n WAIT(1)\n WAIT(a)\n WAIT(2)", "1 "));
}

// An expected "" means that nothing is left to run, then the buffer stays the same
static bool isTrimmed(const char* script, const char* expected) {
    const uint32_t size   = strlen(script);
    uint8_t*       buffer = malloc(size);
    uint32_t       newSize;
    bool           result;

    memcpy(buffer, script, size);
    newSize = trimScript(&buffer, size);
    if (expected[0] == '\0') {
        result = newSize == 0 && memcmp(buffer, script, size) == 0;
    } else {
        result = newSize == strlen(expected) + 1 && memcmp(buffer, expected, newSize) == 0;
    }
    free(buffer);
    return result;
}

static void testTrim(void) {
    char line[120];

    startTest("Scripts: comments and spaces");
    CHECK(isTrimmed("  WAIT ( 1 )  # Comment\n\n\t# Another one\nEND", "WAIT(1)\nEND"));
    CHECK(isTrimmed("LCDW(0, \"a \tb\")\n", "LCDW(0,\"a  b\")"));
    CHECK(isTrimmed("LCDW(0, \"Bank #1\") # \"Comment\"\nEND", "LCDW(0,\"Bank #1\")\nEND"));
    CHECK(isTrimmed("WAIT(1)\r\n\r\n  \r\nEND\r\n", "WAIT(1)\nEND")); // Made with Windows
    CHECK(isTrimmed("\r\n# Comment\n  \n", ""));
    CHECK(isTrimmed("", ""));

    // 99 characters are fine, also at the end of the file. The rest is cut off, runScript() stops there.
    strcpy(line, "WAIT(1)\n");
    memset(&line[8], ' ', 111);
    line[119] = '\0';
    CHECK(isTrimmed(line, "WAIT(1)"));
    for (int length = 98; length <= 101; length++) {
        char script[150], text[120];

        memset(text, 'x', sizeof(text));
        text[length - strlen("LCDW(0,\"\")")] = '\0';
        sprintf(script, "LCDW(0,\"%s\")", text);
        sprintf(line, length < 100 ? "[%s] " : "", text);
        CHECK(strlen(script) == length && isResult(script, line));
    }
}

static void testDamagedScripts(void) {
    static const char original[] = "VAR button = 0\nVAR count = 10\nVARpin # Comment\n$loop\nbutton = XPAD()\nbutton = XPAD(xpadA)\n"
                                   "pin = GPI(1)\npin = SPIR()\nIF(button == xpadA)\n IF(count >= 0x20)\n  count = count / 2\n ELSE\n"
                                   "  count = count << pin\n ENDIF\n GOTO loop\nENDIF\ncount = 100 / count\nIF(count != 5)\n GPO(0, pin)\n"
                                   " SPIW(count)\n FAN(50)\n LED(\"rgox\")\n LCDR\n LCDC(0)\n LCDB(100)\n LCDP(1)\n"
                                   " LCDW(0, \"Hello, (world)\", 14)\n WAIT(100)\n BOOT(BNK512)\n END\nENDIF\nWAIT(1)\n";
    static char       text[4096];
    int               parameters[] = {1, 2};

    startTest("Scripts: damaged files");
    for (int i = 0; i < 4000; i++) {
        uint8_t* buffer;
        uint32_t size;

        startRandom(i);
        memcpy(text, original, strlen(original));
        size   = damageText(text, strlen(original), sizeof(text));
        buffer = malloc(size); // To notice when it reads past the end
        memcpy(buffer, text, size);
        waits[0]  = '\0';
        linesLeft = 500;
        size      = trimScript(&buffer, size);
        __real_runScript(buffer, size, pickRandom(3), parameters);
        free(buffer);
    }
}

void testScripts(void) {
    testTrim();
    testMath();
    testNegativeNumbers();
    testConditions();
    testTexts();
    testUnknownNames();
    testDamagedScripts();
}
