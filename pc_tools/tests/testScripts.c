#include "boot.h"
#include "fakes.h"
#include "string.h"
#include "tests.h"
#include "xblast/scriptEngine/functionsAccessor.h"
#include "xblast/scriptEngine/xblastScriptEngine.h"

// The one of the script engine. runScript() only remembers the script, for the other tests.
void        __real_runScript(unsigned char *file, unsigned int fileSize, int paramCount, int *param);

static char waits[500]; // Value of each WAIT that was run
static int  linesLeft;

bool        waitFunction(int ms) {
    char text[20];

    sprintf(text, "%d ", ms);
    if (strlen(waits) + strlen(text) < sizeof(waits)) {
        strcpy(&waits[strlen(waits)], text);
    }
    return true;
}

// Called for each line. Stops scripts that never end.
bool emergencyEscape(void) {
    return linesLeft-- <= 0;
}

static bool isResult(const char *script, const char *expected) {
    unsigned int   size   = strlen(script);
    unsigned char *buffer = malloc(size);
    bool           same;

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
    // A division by zero would hang the console
    CHECK(isResult("VAR a\n VAR b\n WAIT(1)\n a = 100 / b\n WAIT(2)", "1 "));
    CHECK(isResult("VAR a\n VAR b\n a = 0 / 5\n WAIT(a)", "0 "));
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

void testScripts(void) {
    testMath();
    testNegativeNumbers();
    testConditions();
}
