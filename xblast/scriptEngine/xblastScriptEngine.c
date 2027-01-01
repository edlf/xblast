// SPDX-License-Identifier: GPL-2.0-or-later

/*
 *
 *  Created on: Jan 14, 2015
 *      Author: bennydiamond
 */

#ifdef SCRIPTCHECKER
#include "wrapper.h"
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#else
#include "ModchipRegisters.h"
#include "drivers/usb/sys/xpad.h"
#include "lib/misc/backgroundTasks.h"
#include "stdlib.h"
#include "string.h"
#include "xblast/modchip/BootLCD.h"
#include "xblastScriptEngine.h"

// Only the PC script checker reports errors. It goes through all the lines once, without following IF, GOTO and END.
#define CHECK_ONLY false
#define checkedLine(position)
#define scriptError(...)
#endif
#include "functionsAccessor.h"
#include <limits.h>

#define MAXARGUMENTS         5
#define MAXINSTRUCTIONLENGTH 100 // 100 character long seems acceptable

typedef enum {
    ARGTYPE_UNKNOWN, // No argument
    ARGTYPE_FUNCTION,
    ARGTYPE_OPERATOR,
    ARGTYPE_VARIABLE,
    ARGTYPE_NUMERIC,
    ARGTYPE_STRING
} ArgumentType;

// Comparisons come first, and calculations last
typedef enum {
    OPTYPE_NONE = -1,
    OPTYPE_EQ_EQ,
    OPTYPE_NOT_EQ,
    OPTYPE_GREATER,
    OPTYPE_LOWER,
    OPTYPE_GREATER_EQ,
    OPTYPE_LOWER_EQ,
    OPTYPE_EQ,
    OPTYPE_PLUS,
    OPTYPE_MINUS,
    OPTYPE_MULT,
    OPTYPE_DIVIDE,
    OPTYPE_MOD,
    OPTYPE_SHIFTUP,
    OPTYPE_SHIFTDOWN,
    OPERATOR_COUNT
} OperatorType;

typedef enum {
    FUNCTION_IF,
    FUNCTION_ELSE,
    FUNCTION_ENDIF,
    FUNCTION_GOTO,
    FUNCTION_GPI,
    FUNCTION_GPO,
    FUNCTION_WAIT,
    FUNCTION_BOOT,
    FUNCTION_FAN,
    FUNCTION_LED,
    FUNCTION_LCDW,
    FUNCTION_LCDC,
    FUNCTION_LCDR,
    FUNCTION_LCDB,
    FUNCTION_LCDP,
    FUNCTION_VAR,
    FUNCTION_SPIR,
    FUNCTION_SPIW,
    FUNCTION_XPAD,
    FUNCTION_END,
    FUNCTION_COUNT
} ScriptFunction;

static const char* const operatorNames[OPERATOR_COUNT] = {
    [OPTYPE_EQ_EQ]      = "==",
    [OPTYPE_NOT_EQ]     = "!=",
    [OPTYPE_GREATER]    = ">",
    [OPTYPE_LOWER]      = "<",
    [OPTYPE_GREATER_EQ] = ">=",
    [OPTYPE_LOWER_EQ]   = "<=",
    [OPTYPE_EQ]         = "=",
    [OPTYPE_PLUS]       = "+",
    [OPTYPE_MINUS]      = "-",
    [OPTYPE_MULT]       = "*",
    [OPTYPE_DIVIDE]     = "/",
    [OPTYPE_MOD]        = "%",
    [OPTYPE_SHIFTUP]    = "<<",
    [OPTYPE_SHIFTDOWN]  = ">>",
};

static const char* const functionNames[FUNCTION_COUNT] = {
    [FUNCTION_IF]    = "IF",
    [FUNCTION_ELSE]  = "ELSE",
    [FUNCTION_ENDIF] = "ENDIF",
    [FUNCTION_GOTO]  = "GOTO",
    [FUNCTION_GPI]   = "GPI",
    [FUNCTION_GPO]   = "GPO",
    [FUNCTION_WAIT]  = "WAIT",
    [FUNCTION_BOOT]  = "BOOT",
    [FUNCTION_FAN]   = "FAN",
    [FUNCTION_LED]   = "LED",
    [FUNCTION_LCDW]  = "LCDW",
    [FUNCTION_LCDC]  = "LCDC",
    [FUNCTION_LCDR]  = "LCDR",
    [FUNCTION_LCDB]  = "LCDB",
    [FUNCTION_LCDP]  = "LCDP",
    [FUNCTION_VAR]   = "VAR",
    [FUNCTION_SPIR]  = "SPIR",
    [FUNCTION_SPIW]  = "SPIW",
    [FUNCTION_XPAD]  = "XPAD",
    [FUNCTION_END]   = "END",
};

// The lists start with the last one that was added

typedef struct Variable {
    struct Variable* next;
    int              value;
    bool             readOnly;
    char             name[];
} Variable;

typedef struct Label {
    struct Label* next;
    int           position;
    char          name[];
} Label;

// The positions are the ones after the line, -1 if there's no such line
typedef struct IfStatement {
    struct IfStatement* next;
    int                 ifPosition;
    int                 elsePosition;
    int                 endifPosition;
    bool                validAssertion;
} IfStatement;

typedef struct {
    bool         exist;
    ArgumentType type;
    int          value;                      // Function, operator, or value of the variable or number. A text has none.
    char         text[MAXINSTRUCTIONLENGTH]; // As written in the script, but without the "" of a text
} Argument;

typedef struct {
    const uint8_t* file;
    uint32_t       fileSize;
    uint32_t       position; // Start of the next line to run
    Variable*      variables;
    Label*         labels;
    IfStatement*   ifStatements;

    // Line being run. It's calculated from right to left.
    Argument       arguments[MAXARGUMENTS];
    int            accumulator;
    bool           accumulatorInUse;
    OperatorType   pendingOperator; // To use with the next value on the left
} ScriptState;

static Variable* findVariable(const ScriptState* state, const char* name) {
    for (Variable* variable = state->variables; variable != NULL; variable = variable->next) {
        if (strcmp(variable->name, name) == 0) {
            return variable;
        }
    }
    return NULL;
}

// Does nothing if it already exists
static void addVariable(ScriptState* state, const char* name, int value, bool readOnly) {
    Variable* variable;

    if (findVariable(state, name) != NULL) {
        return;
    }

    variable = malloc(sizeof(Variable) + strlen(name) + 1);
    if (variable == NULL) {
        return;
    }
    strcpy(variable->name, name);
    variable->value    = value;
    variable->readOnly = readOnly;
    variable->next     = state->variables;
    state->variables   = variable;
}

static void addFirstVariables(ScriptState* state, int paramCount, const int* param) {
    static const struct {
        const char* name;
        int         value;
    } constants[] = {
        {        "BNK512",                     BNK512},
        {        "BNK256",                     BNK256},
        {         "BNKOS",                      BNKOS},
        {   "BNKFULLTSOP",                BNKFULLTSOP},
        { "BNKTSOPSPLIT0",              BNKTSOPSPLIT0},
        { "BNKTSOPSPLIT1",              BNKTSOPSPLIT1},
        {"BNKXENIUM256_1",   FlashBank_Xenium256Bank1},
        {"BNKXENIUM256_2",   FlashBank_Xenium256Bank2},
        {"BNKXENIUM256_3",   FlashBank_Xenium256Bank3},
        {"BNKXENIUM256_4",   FlashBank_Xenium256Bank4},
        {"BNKXENIUM512_1",   FlashBank_Xenium512Bank1},
        {"BNKXENIUM512_2",   FlashBank_Xenium512Bank2},
        {"BNKXENIUM512_3",   FlashBank_Xenium512Bank3},
        {  "BNKXENIUM1MB",    FlashBank_Xenium1MBBank},
        {         "xpadA",     TRIGGER_XPAD_KEY_A + 1},
        {         "xpadB",     TRIGGER_XPAD_KEY_B + 1},
        {         "xpadX",     TRIGGER_XPAD_KEY_X + 1},
        {         "xpadY",     TRIGGER_XPAD_KEY_Y + 1},
        {        "xpadBl", TRIGGER_XPAD_KEY_BLACK + 1},
        {         "xpadW", TRIGGER_XPAD_KEY_WHITE + 1},
    };
    // As many as there can be, whichever modchip it is. Same names as in xblast.cfg.
    static const struct {
        const char* format;
        int         count;
        uint8_t     firstBank;
    } modxoBanks[] = {
        {"BNKMODXO256_%u", 16, MODXO_256KB_BANK(1)},
        {"BNKMODXO512_%u",  8, MODXO_512KB_BANK(1)},
        {"BNKMODXO1MB_%u",  4,   MODXO_1MB_BANK(1)},
    };
    char name[20];

    for (int i = 0; i < paramCount; i++) {
        sprintf(name, "_param%u", i);
        addVariable(state, name, param[i], false);
    }
    for (int i = 0; i < sizeof(constants) / sizeof(constants[0]); i++) {
        addVariable(state, constants[i].name, constants[i].value, true);
    }
    for (int i = 0; i < sizeof(modxoBanks) / sizeof(modxoBanks[0]); i++) {
        for (int j = 0; j < modxoBanks[i].count; j++) {
            sprintf(name, modxoBanks[i].format, j + 1);
            addVariable(state, name, modxoBanks[i].firstBank + j, true);
        }
    }
}

static const Label* findLabel(const ScriptState* state, const char* name) {
    for (const Label* label = state->labels; label != NULL; label = label->next) {
        if (strcmp(label->name, name) == 0) {
            return label;
        }
    }
    return NULL;
}

static void addLabel(ScriptState* state, const char* name, int position) {
    Label* label;

    if (name[0] == '\0') {
        scriptError("Label without a name");
        return;
    }
    if (findLabel(state, name) != NULL) {
        scriptError("Label \"%s\" already exists, GOTO goes to the first one", name);
        return;
    }

    label = malloc(sizeof(Label) + strlen(name) + 1);
    if (label == NULL) {
        return;
    }
    strcpy(label->name, name);
    label->position = position;
    label->next     = state->labels;
    state->labels   = label;
}

static bool addIfStatement(ScriptState* state, int position) {
    IfStatement* statement = malloc(sizeof(IfStatement));

    if (statement == NULL) {
        return false;
    }
    statement->ifPosition     = position;
    statement->elsePosition   = -1;
    statement->endifPosition  = -1;
    statement->validAssertion = false;
    statement->next           = state->ifStatements;
    state->ifStatements       = statement;
    return true;
}

// The last IF that has no ENDIF yet
static IfStatement* findOpenIfStatement(const ScriptState* state) {
    IfStatement* statement = state->ifStatements;

    while (statement != NULL && statement->endifPosition != -1) {
        statement = statement->next;
    }
    return statement;
}

static void freeLists(ScriptState* state) {
    while (state->variables != NULL) {
        Variable* variable = state->variables;
        state->variables   = variable->next;
        free(variable);
    }
    while (state->labels != NULL) {
        Label* label  = state->labels;
        state->labels = label->next;
        free(label);
    }
    while (state->ifStatements != NULL) {
        IfStatement* statement = state->ifStatements;
        state->ifStatements    = statement->next;
        free(statement);
    }
}

static uint32_t findLineEnd(const uint8_t* file, uint32_t fileSize, uint32_t position) {
    while (position < fileSize && file[position] != '\n') {
        position++;
    }
    return position;
}

// trimScript() already cut the lines that are longer than that
typedef char    Line[MAXINSTRUCTIONLENGTH + 1];

// Returns the position of the next line
static uint32_t readLine(const ScriptState* state, uint32_t position, Line line) {
    const uint32_t end    = findLineEnd(state->file, state->fileSize, position);
    uint32_t       length = end - position;

    if (length > MAXINSTRUCTIONLENGTH) {
        length = MAXINSTRUCTIONLENGTH;
    }
    memcpy(line, &state->file[position], length);
    line[length] = '\0';
    return end + 1;
}

static void findLabels(ScriptState* state) {
    uint32_t next;
    Line     line;

    for (uint32_t position = 0; position < state->fileSize; position = next) {
        next = readLine(state, position, line);
        checkedLine(position);
        if (line[0] == '$') {
            addLabel(state, &line[1], position);
        }
    }
}

// Alone on its line, or followed by (
static bool isFunctionLine(const char* line, ScriptFunction function) {
    const int length = strlen(functionNames[function]);

    return strncmp(line, functionNames[function], length) == 0 && (line[length] == '\0' || line[length] == '(');
}

// Returns false to not start the script, if there is an ELSE or ENDIF without IF
static bool findIfStatements(ScriptState* state) {
    uint32_t next;
    Line     line;

    for (uint32_t position = 0; position < state->fileSize; position = next) {
        IfStatement* statement = findOpenIfStatement(state);

        next                   = readLine(state, position, line);
        checkedLine(position);
        if (isFunctionLine(line, FUNCTION_IF)) {
            if (addIfStatement(state, next) == false) {
                return false;
            }
        } else if (isFunctionLine(line, FUNCTION_ELSE)) {
            if (statement != NULL && statement->elsePosition == -1) {
                statement->elsePosition = next;
            } else {
                scriptError("ELSE without IF");
                if (CHECK_ONLY == false) {
                    return false;
                }
            }
        } else if (isFunctionLine(line, FUNCTION_ENDIF)) {
            if (statement != NULL) {
                statement->endifPosition = next;
            } else {
                scriptError("ENDIF without IF");
                if (CHECK_ONLY == false) {
                    return false;
                }
            }
        }
    }

    if (CHECK_ONLY) {
        for (const IfStatement* statement = state->ifStatements; statement != NULL; statement = statement->next) {
            if (statement->endifPosition == -1) {
                checkedLine(statement->ifPosition - 1);
                scriptError("IF without ENDIF");
            }
        }
    }
    return true;
}

static bool isValue(const Argument* argument) {
    return argument->type == ARGTYPE_VARIABLE || argument->type == ARGTYPE_NUMERIC;
}

// Numbers and operators have no name
static bool hasText(const Argument* argument) {
    return argument->type == ARGTYPE_FUNCTION || argument->type == ARGTYPE_VARIABLE || argument->type == ARGTYPE_STRING;
}

// Anything that isn't known is a text too, such as a variable that doesn't exist
static bool isTextAllowed(const Argument* arguments, int index) {
    if (arguments[0].type != ARGTYPE_FUNCTION) {
        return false;
    }
    switch (arguments[0].value) {
    case FUNCTION_GOTO:
    case FUNCTION_LED:
    case FUNCTION_VAR:
        return index == 1;
    case FUNCTION_LCDW:
        return index == 2;
    default:
        return false;
    }
}

// Only for the script checker
static void checkText(const Argument* arguments, int index) {
    const char* text    = arguments[index].text;
    const int   length  = strlen(text);
    const bool  allowed = isTextAllowed(arguments, index);

    if (text[0] != '\"') {
        // Labels, LED patterns and new variables aren't quoted. The text of LCDW should be.
        if (allowed == false || arguments[0].value == FUNCTION_LCDW) {
            scriptError("Unknown %s \"%s\"", index == 0 ? "function or variable" : "variable or operator", text);
        }
    } else if (length < 2 || text[length - 1] != '\"') {
        scriptError("Missing \" at the end of the text");
    } else if (index == 0) {
        scriptError("Line doesn't start with a function or a variable");
    } else if (allowed == false) {
        scriptError("Expected a value instead of %s", text);
    }
}

// Only for the script checker. variable = value, variable = value + value, or variable = function
static void checkAssignment(const Argument* arguments) {
    if (arguments[0].type == ARGTYPE_NUMERIC || arguments[0].type == ARGTYPE_OPERATOR) {
        scriptError("Line doesn't start with a function or a variable");
        return;
    }
    if (arguments[0].type != ARGTYPE_VARIABLE) {
        return;
    }

    if (arguments[1].type != ARGTYPE_OPERATOR || arguments[1].value != OPTYPE_EQ) {
        scriptError("Expected = after the variable");
    } else if (arguments[2].exist == false || arguments[2].type == ARGTYPE_OPERATOR) {
        scriptError("Expected a value after =");
    } else if (arguments[2].type != ARGTYPE_FUNCTION && arguments[3].exist) {
        if (arguments[3].type != ARGTYPE_OPERATOR || arguments[3].value < OPTYPE_PLUS || arguments[4].exist == false || arguments[4].type == ARGTYPE_OPERATOR) {
            scriptError("Improper calculation");
        } else if ((arguments[3].value == OPTYPE_DIVIDE || arguments[3].value == OPTYPE_MOD) && arguments[4].type == ARGTYPE_NUMERIC && arguments[4].value == 0) {
            scriptError("Division by zero");
        }
    }
}

static bool isOneOf(char character, const char* characters) {
    return character != '\0' && strchr(characters, character) != NULL;
}

static bool isDigit(char character) {
    return character >= '0' && character <= '9';
}

// Of the operator at the start of the text, 0 if there's none. More than one = isn't an operator, but still one argument.
static int getOperatorLength(const char* text) {
    int length = 1;

    if (strncmp(text, "<<", 2) == 0 || strncmp(text, ">>", 2) == 0) {
        return 2;
    }
    if (isOneOf(text[0], "+-*/%")) {
        return 1;
    }
    if (isOneOf(text[0], "=<>") || strncmp(text, "!=", 2) == 0) {
        while (text[length] == '=') {
            length++;
        }
        return length;
    }
    return 0;
}

static int getArgumentLength(const char* line, int start) {
    const char* text       = &line[start];
    // The minus sign is part of the number if there is nothing before it to subtract from
    const bool  isNegative = start > 0 && text[0] == '-' && isDigit(text[1]) && isOneOf(line[start - 1], "=<>+-*/%(,");
    int         length     = 1;

    // Nothing has to separate these two from what follows
    if (start == 0 && strncmp(line, "VAR", 3) == 0) {
        return 3;
    }
    if (start == 0 && strncmp(line, "GOTO", 4) == 0) {
        return 4;
    }
    if (isNegative == false && getOperatorLength(text) != 0) {
        return getOperatorLength(text);
    }

    // Function, name or number
    while (text[length - 1] != '\"' && text[length] != '\0' && isOneOf(text[length], "(),+-*/%=<>!") == false) {
        length++;
    }
    // Text, up to the next "
    if (text[length - 1] == '\"') {
        while (text[length] != '\0' && text[length] != '\"') {
            length++;
        }
        if (text[length] == '\"') {
            length++;
        }
    }
    return length;
}

static void splitLine(Argument* arguments, const char* line) {
    int count = 0, position = 0;

    memset(arguments, 0, MAXARGUMENTS * sizeof(Argument));
    while (count < MAXARGUMENTS && line[position] != '\0') {
        const int length       = getArgumentLength(line, position);

        arguments[count].exist = true;
        memcpy(arguments[count].text, &line[position], length); // The rest is already 0
        count++;
        position += length;
        while (isOneOf(line[position], "(,)")) {
            position++;
        }
    }
    if (line[position] != '\0') {
        scriptError("Too many values, the end of the line is ignored");
    }
}

// Returns its index, -1 if it isn't in the list
static int findName(const char* const* names, int count, const char* name) {
    for (int i = 0; i < count; i++) {
        if (strcmp(names[i], name) == 0) {
            return i;
        }
    }
    return -1;
}

// Sets the type and value of an argument from its text
static void decodeArgument(const ScriptState* state, Argument* argument) {
    const char*     text          = argument->text;
    const int       function      = findName(functionNames, FUNCTION_COUNT, text);
    const int       operatorFound = findName(operatorNames, OPERATOR_COUNT, text);
    const Variable* variable      = findVariable(state, text);

    if (function != -1) {
        argument->type  = ARGTYPE_FUNCTION;
        argument->value = function;
    } else if (operatorFound != -1) {
        argument->type  = ARGTYPE_OPERATOR;
        argument->value = operatorFound;
    } else if (variable != NULL) {
        argument->type  = ARGTYPE_VARIABLE;
        argument->value = variable->value;
    } else if (isDigit(text[0]) || text[0] == '-') {
        argument->type  = ARGTYPE_NUMERIC;
        argument->value = strtol(text, NULL, 0);
    } else {
        argument->type = ARGTYPE_STRING;
    }
}

static void removeQuotes(char* text) {
    const int length = strlen(text);

    if (length < 2) {
        text[0] = '\0';
    } else {
        memmove(text, &text[1], length - 2);
        text[length - 2] = '\0';
    }
}

// Argument 0 is either a function or a variable.
// Returns false to stop the script, if there is a text or an unknown name where a value is needed.
static bool parseArguments(ScriptState* state, const char* line) {
    Argument* arguments = state->arguments;

    splitLine(arguments, line);
    for (int i = 0; i < MAXARGUMENTS && arguments[i].exist; i++) {
        decodeArgument(state, &arguments[i]);
        if (arguments[i].type == ARGTYPE_STRING) {
            if (CHECK_ONLY) {
                checkText(arguments, i);
            } else if (isTextAllowed(arguments, i) == false) {
                return false;
            }
            if (arguments[i].text[0] == '\"') {
                removeQuotes(arguments[i].text);
            }
        }
    }
    if (CHECK_ONLY) {
        checkAssignment(arguments);
    }
    return true;
}

// position is the one after the line of the function: FUNCTION_IF, FUNCTION_ELSE or FUNCTION_ENDIF.
// It's the last IF of the script if findIfStatements() didn't recognize that line, NULL if there's none at all.
static IfStatement* findIfStatement(const ScriptState* state, ScriptFunction function, int position) {
    for (IfStatement* statement = state->ifStatements; statement != NULL; statement = statement->next) {
        if ((function == FUNCTION_IF && statement->ifPosition == position) ||
            (function == FUNCTION_ELSE && statement->elsePosition == position) ||
            (function == FUNCTION_ENDIF && statement->endifPosition == position)) {
            return statement;
        }
    }
    return state->ifStatements;
}

static bool compare(int left, OperatorType operator, int right) {
    switch (operator) {
    case OPTYPE_EQ_EQ:
        return left == right;
    case OPTYPE_NOT_EQ:
        return left != right;
    case OPTYPE_GREATER:
        return left > right;
    case OPTYPE_LOWER:
        return left < right;
    case OPTYPE_GREATER_EQ:
        return left >= right;
    case OPTYPE_LOWER_EQ:
        return left <= right;
    default:
        return false;
    }
}

// The functions below return false to stop the script

static bool runIf(ScriptState* state, int index) {
    const Argument* arguments = &state->arguments[index];

    if (index > 1 || arguments[1].exist == false || arguments[2].exist == false || arguments[3].exist == false) {
        scriptError("Improper IF, expected IF(value == value)");
        return CHECK_ONLY;
    }
    if (CHECK_ONLY && (arguments[2].type != ARGTYPE_OPERATOR || arguments[2].value > OPTYPE_LOWER_EQ)) {
        scriptError("Improper comparison in IF");
    }

    IfStatement* statement = findIfStatement(state, FUNCTION_IF, state->position);
    if (statement == NULL) {
        return false;
    }
    statement->validAssertion = compare(arguments[1].value, arguments[2].value, arguments[3].value);
    if (CHECK_ONLY == false && statement->validAssertion == false) {
        // Without an ENDIF, -1 is after the end of the file
        state->position = statement->elsePosition != -1 ? statement->elsePosition : statement->endifPosition;
    }
    return true;
}

// The IF was true, its ELSE is skipped
static bool runElse(ScriptState* state) {
    const IfStatement* statement = findIfStatement(state, FUNCTION_ELSE, state->position);

    if (statement == NULL) {
        return false;
    }
    if (statement->validAssertion) {
        state->position = statement->endifPosition;
    }
    return true;
}

static bool runEndif(ScriptState* state) {
    IfStatement* statement = findIfStatement(state, FUNCTION_ENDIF, state->position);

    if (statement == NULL) {
        return false;
    }
    statement->validAssertion = false;
    return true;
}

static void runGoto(ScriptState* state, int index) {
    const char*  name = state->arguments[1].text;
    const Label* label;

    if (index != 0 || hasText(&state->arguments[1]) == false) {
        scriptError("Improper GOTO, expected GOTO label");
        return;
    }

    label = findLabel(state, name);
    if (label == NULL) {
        scriptError("Label \"%s\" not found", name);
    } else if (CHECK_ONLY == false) {
        state->position = label->position;
    }
}

static bool runVar(ScriptState* state, int index) {
    const Argument* arguments = state->arguments;

    if (index != 0 || hasText(&arguments[1]) == false) {
        scriptError("Improper VAR, expected VAR name or VAR name = value");
        return CHECK_ONLY;
    }
    addVariable(state, arguments[1].text, arguments[3].value, false); // 0 if there is none
    if (CHECK_ONLY && arguments[2].exist &&
        (arguments[2].type != ARGTYPE_OPERATOR || arguments[2].value != OPTYPE_EQ || arguments[3].exist == false || arguments[3].type == ARGTYPE_OPERATOR || arguments[4].exist)) {
        scriptError("Improper VAR, expected VAR name or VAR name = value");
    }
    return true;
}

static void setAccumulator(ScriptState* state, int value) {
    state->accumulator      = value;
    state->accumulatorInUse = true;
}

static void runXpad(ScriptState* state) {
    const Argument* button = &state->arguments[3];
    int             result = 0;

    if (state->arguments[0].type != ARGTYPE_VARIABLE || state->arguments[1].exist == false) {
        scriptError("Improper XPAD, expected variable = XPAD() or variable = XPAD(button)");
        return;
    }

    if (button->exist == false) { // Any button
        for (int i = TRIGGER_XPAD_KEY_A + 1; i <= TRIGGER_XPAD_KEY_WHITE + 1 && result == 0; i++) {
            result = XPADRead(i);
        }
    } else if (button->type != ARGTYPE_VARIABLE) {
        scriptError("Improper XPAD, expected a button such as xpadA");
    } else if (button->value >= TRIGGER_XPAD_KEY_A + 1 && button->value <= TRIGGER_XPAD_KEY_WHITE + 1) {
        result = XPADRead(button->value);
    }
    setAccumulator(state, result);
}

static bool runFunction(ScriptState* state, int index) {
    const Argument* arguments = state->arguments;

    switch (arguments[index].value) {
    case FUNCTION_IF:
        return runIf(state, index);
    case FUNCTION_ELSE:
        return CHECK_ONLY || runElse(state); // Already checked by findIfStatements
    case FUNCTION_ENDIF:
        return CHECK_ONLY || runEndif(state);
    case FUNCTION_GOTO:
        runGoto(state, index);
        break;
    case FUNCTION_VAR:
        return runVar(state, index);
    case FUNCTION_END:
        return CHECK_ONLY;
    case FUNCTION_GPI:
        if (arguments[0].type == ARGTYPE_VARIABLE && arguments[3].exist) {
            setAccumulator(state, gpiFunction(arguments[3].value));
        } else {
            scriptError("Improper GPI, expected variable = GPI(port)");
        }
        break;
    case FUNCTION_GPO:
        if (arguments[1].exist && arguments[2].exist) {
            gpoFunction(arguments[1].value, arguments[2].value);
        } else {
            scriptError("Improper GPO, expected GPO(port, value)");
        }
        break;
    case FUNCTION_WAIT:
        if (isValue(&arguments[1])) {
            waitFunction(arguments[1].value);
        } else {
            scriptError("Improper WAIT, expected WAIT(milliseconds)");
        }
        break;
    case FUNCTION_BOOT:
        if (isValue(&arguments[1])) {
            bootFunction((FlashBank)arguments[1].value);
        } else {
            scriptError("Improper BOOT, expected BOOT(bank)");
        }
        break;
    case FUNCTION_FAN:
        if (isValue(&arguments[1])) {
            fanFunction(arguments[1].value);
        } else {
            scriptError("Improper FAN, expected FAN(speed)");
        }
        break;
    case FUNCTION_LED:
        if (hasText(&arguments[1])) {
            ledFunction(arguments[1].text);
        } else {
            scriptError("Improper LED, expected LED(\"pattern\")");
        }
        break;
    case FUNCTION_LCDW:
        if (arguments[1].exist && arguments[2].type == ARGTYPE_STRING) {
            lcdPrintFunction(arguments[1].value, arguments[2].text, isValue(&arguments[3]) ? arguments[3].value : xLCD.LineSize);
        } else {
            scriptError("Improper LCDW, expected LCDW(line, \"text\") or LCDW(line, \"text\", length)");
        }
        break;
    case FUNCTION_LCDC:
        if (isValue(&arguments[1])) {
            lcdClearLineFunction(arguments[1].value);
        } else {
            scriptError("Improper LCDC, expected LCDC(line)");
        }
        break;
    case FUNCTION_LCDR:
        lcdResetFunction();
        break;
    case FUNCTION_LCDB:
        if (isValue(&arguments[1])) {
            lcdBacklightFunction(arguments[1].value);
        } else {
            scriptError("Improper LCDB, expected LCDB(value)");
        }
        break;
    case FUNCTION_LCDP:
        if (isValue(&arguments[1])) {
            lcdPowerFunction(arguments[1].value);
        } else {
            scriptError("Improper LCDP, expected LCDP(value)");
        }
        break;
    case FUNCTION_SPIR:
        if (arguments[0].type == ARGTYPE_VARIABLE && arguments[1].exist) {
            setAccumulator(state, SPIRead());
        } else {
            scriptError("Improper SPIR, expected variable = SPIR()");
        }
        break;
    case FUNCTION_SPIW:
        if (isValue(&arguments[1])) {
            SPIWrite(arguments[1].value);
        } else {
            scriptError("Improper SPIW, expected SPIW(value)");
        }
        break;
    case FUNCTION_XPAD:
        runXpad(state);
        break;
    default:
        return false;
    }
    return true;
}

// The accumulator has what is on the right of value. Results that don't fit lose their upper bits, that's only defined for
// unsigned numbers. The CPU also only looks at the lower 5 bits of a shift.
static bool calculate(ScriptState* state, int value) {
    if (state->accumulatorInUse == false) {
        setAccumulator(state, value);
        return true;
    }

    switch (state->pendingOperator) {
    case OPTYPE_PLUS:
        state->accumulator = (uint32_t)value + state->accumulator;
        break;
    case OPTYPE_MINUS:
        state->accumulator = (uint32_t)value - state->accumulator;
        break;
    case OPTYPE_MULT:
        state->accumulator = (uint32_t)value * state->accumulator;
        break;
    case OPTYPE_DIVIDE:
    case OPTYPE_MOD:
        // The CPU exception would hang the console. The result of the second one doesn't fit.
        if (state->accumulator == 0 || (value == INT_MIN && state->accumulator == -1)) {
            return CHECK_ONLY;
        }
        state->accumulator = state->pendingOperator == OPTYPE_DIVIDE ? value / state->accumulator : value % state->accumulator;
        break;
    case OPTYPE_SHIFTUP:
        state->accumulator = value << (state->accumulator & 31);
        break;
    case OPTYPE_SHIFTDOWN:
        state->accumulator = value >> (state->accumulator & 31);
        break;
    default: // No calculation between both values
        break;
    }
    return true;
}

static bool runArguments(ScriptState* state) {
    const Argument* arguments = state->arguments;

    state->accumulatorInUse   = false;
    state->pendingOperator    = OPTYPE_NONE;

    for (int i = MAXARGUMENTS - 1; i >= 0; i--) {
        bool keepRunning = true;

        if (arguments[i].type == ARGTYPE_FUNCTION) {
            keepRunning = runFunction(state, i);
        } else if (arguments[i].type == ARGTYPE_OPERATOR) {
            state->pendingOperator = arguments[i].value;
        } else if (i == 0 && arguments[i].type == ARGTYPE_VARIABLE) {
            if (state->accumulatorInUse && arguments[1].type == ARGTYPE_OPERATOR && arguments[1].value == OPTYPE_EQ) {
                Variable* variable = findVariable(state, arguments[0].text);

                if (variable->readOnly == false) {
                    variable->value = state->accumulator;
                }
            }
        } else if (isValue(&arguments[i])) {
            keepRunning = calculate(state, arguments[i].value);
        }

        if (keepRunning == false) {
            return false;
        }
    }
    return true;
}

static bool runLine(ScriptState* state) {
    Line line;

    checkedLine(state->position);
    state->position = readLine(state, state->position, line); // IF, ELSE and GOTO change it to run another line

    if (line[0] == '$') { // Label
        return true;
    }
    if (strlen(line) >= MAXINSTRUCTIONLENGTH) {
        scriptError("Line is too long, the limit is %d characters without the spaces", MAXINSTRUCTIONLENGTH - 1);
        return CHECK_ONLY;
    }
    if (emergencyEscape()) {
        return false;
    }
    return parseArguments(state, line) && runArguments(state);
}

void runScript(const uint8_t* file, uint32_t fileSize, int paramCount, const int* param) {
    ScriptState state;

    memset(&state, 0, sizeof(state));
    state.file     = file;
    state.fileSize = fileSize;

    addFirstVariables(&state, paramCount, param);
    findLabels(&state);
    if (findIfStatements(&state)) {
        while (state.position < fileSize) {
            runBackgroundTasks();
            if (runLine(&state) == false) {
                break;
            }
        }
    }

    freeLists(&state);
}

// Copies a line without comments, and without spaces outside of a text. Returns its new length.
static int trimLine(uint8_t* trimmed, const uint8_t* line, int length) {
    bool isInsideText = false;
    int  newLength    = 0;

    if (length > 0 && line[length - 1] == '\r') { // Made with Windows
        length--;
    }

    // The rest of a line that's too long isn't needed, runScript() refuses it
    for (int i = 0; i < length && line[i] != '\0' && newLength < MAXINSTRUCTIONLENGTH; i++) {
        if (line[i] == '#' && isInsideText == false) { // Comment
            break;
        }
        if (line[i] == '\"') {
            isInsideText = !isInsideText;
        }
        if (line[i] != ' ' && line[i] != '\t') {
            trimmed[newLength++] = line[i];
        } else if (isInsideText) {
            trimmed[newLength++] = ' ';
        }
    }
    return newLength;
}

// Removes comments, spaces and empty lines. file is replaced by a new buffer.
// Returns its size, or 0 if there is nothing to run. It's the same file then.
int trimScript(uint8_t** file, uint32_t fileSize) {
    uint8_t* const trimmed = malloc(fileSize + 1); // The last line may have no end
    uint32_t       newSize = 0, end;

    if (trimmed == NULL) {
        return 0;
    }

    for (uint32_t position = 0; position < fileSize; position = end + 1) {
        int length;

        end    = findLineEnd(*file, fileSize, position);
        length = trimLine(&trimmed[newSize], &(*file)[position], end - position);
        if (length > 0) {
            newSize += length;
            trimmed[newSize++] = '\n';
        }
    }
    if (newSize == 0) {
        free(trimmed);
        return 0;
    }

    trimmed[newSize - 1] = '\0';
    free(*file);
    *file = trimmed;
    return newSize;
}
