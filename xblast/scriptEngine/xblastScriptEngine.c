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
#include "drivers/usb/sys/xpad.h"
#include "lib/cromwell/cromSystem.h"
#include "lpcmod_v1.h"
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
    OPTYPE_SHIFTDOWN
} OperatorType;

// Always match with functionCallList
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
    NBFUNCTIONCALLS
} ScriptFunction;

typedef struct variableEntry {
    struct variableEntry* previous;
    struct variableEntry* next;
    int                   value;
    char*                 name;
    bool                  readOnly;
} variableEntry;

typedef struct _variableList {
    int            count;
    variableEntry* first;
    variableEntry* last;
} _variableList;

typedef struct labelEntry {
    struct labelEntry* previous;
    struct labelEntry* next;
    int                stringPos;
    char*              name;
} labelEntry;

typedef struct _labelList {
    int         count;
    labelEntry* first;
    labelEntry* last;
} _labelList;

typedef struct ifStatementEntry {
    int                      ifPosition;
    int                      elsePosition;
    int                      endifPosition;
    bool                     validAssertion;
    struct ifStatementEntry* next;
    struct ifStatementEntry* previous;
} ifStatementEntry;

typedef struct _ifStatementList {
    int               count;
    ifStatementEntry* first;
    ifStatementEntry* last;
} _ifStatementList;

typedef struct {
    bool         exist;
    ArgumentType type;
    int          value; // Function, operator, or value of the variable or number. A text has none.
    char*        text;  // Allocated for ARGTYPE_STRING only
} Argument;

typedef struct {
    uint8_t*         file;
    uint32_t         fileSize;
    uint32_t         position; // Start of the next line to run
    _variableList    variables;
    _labelList       labels;
    _ifStatementList ifStatements;

    // Line being run. It's calculated from right to left.
    Argument         arguments[MAXARGUMENTS];
    int              accumulator;
    bool             accumulatorInUse;
    OperatorType     pendingOperator; // To use with the next value on the left
} ScriptState;

static bool  stringDeclaration;

static bool  ifFunction(int param1, uint8_t op, int param2);
static bool  variableFunction(const char* name, int initValue, _variableList* variableList, bool readOnly);
static bool  checkEndOfArgument(const char* compareBuf, int position);
static bool  updateVariable(char* name, int value, _variableList* variableList);


static char* functionCallList[NBFUNCTIONCALLS] = {
    "IF",
    "ELSE",
    "ENDIF",
    "GOTO",
    "GPI",
    "GPO",
    "WAIT",
    "BOOT",
    "FAN",
    "LED",
    "LCDW",
    "LCDC",
    "LCDR",
    "LCDB",
    "LCDP",
    "VAR",
    "SPIR",
    "SPIW",
    "XPAD",
    "END"};


static void         parseFileForLabels(uint8_t* file, uint32_t fileSize, _labelList* labelList);
static void         addNewLabel(struct _labelList* labelList, char* compareBuf, int position);
static bool         parseFileForIFStatements(uint8_t* file, uint32_t fileSize, _ifStatementList* ifStatementList);
static ArgumentType decodeArgument(char* inputArg, int* outNum, char** string, _variableList* variableList);

static void         addVariables(_variableList* variables, int paramCount, const int* param) {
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
        {  "BNKXENIUM1MB",    FlashBank_Xenium1MBBank},
        {         "xpadA",     TRIGGER_XPAD_KEY_A + 1},
        {         "xpadB",     TRIGGER_XPAD_KEY_B + 1},
        {         "xpadX",     TRIGGER_XPAD_KEY_X + 1},
        {         "xpadY",     TRIGGER_XPAD_KEY_Y + 1},
        {        "xpadBl", TRIGGER_XPAD_KEY_BLACK + 1},
        {         "xpadW", TRIGGER_XPAD_KEY_WHITE + 1},
    };
    char name[20];

    for (int i = 0; i < paramCount; i++) {
        sprintf(name, "_param%u", i);
        variableFunction(name, param[i], variables, false);
    }
    for (int i = 0; i < sizeof(constants) / sizeof(constants[0]); i++) {
        variableFunction(constants[i].name, constants[i].value, variables, true);
    }
}

static void clearArguments(Argument* arguments) {
    for (int i = 0; i < MAXARGUMENTS; i++) {
        if (arguments[i].type == ARGTYPE_STRING) {
            free(arguments[i].text);
        }
    }
    memset(arguments, 0, MAXARGUMENTS * sizeof(Argument));
}

static void freeScriptState(ScriptState* state) {
    clearArguments(state->arguments);

    while (state->variables.first != NULL) {
        variableEntry* entry   = state->variables.first;
        state->variables.first = entry->next;
        free(entry->name);
        free(entry);
    }
    while (state->labels.first != NULL) {
        labelEntry* entry   = state->labels.first;
        state->labels.first = entry->next;
        free(entry->name);
        free(entry);
    }
    while (state->ifStatements.first != NULL) {
        ifStatementEntry* entry   = state->ifStatements.first;
        state->ifStatements.first = entry->next;
        free(entry);
    }
}

static bool isValue(const Argument* argument) {
    return argument->type == ARGTYPE_VARIABLE || argument->type == ARGTYPE_NUMERIC;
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
static void checkText(const Argument* arguments, int index, const char* text) {
    const int  length  = strlen(text);
    const bool allowed = isTextAllowed(arguments, index);

    if (text[0] != '\"') {
        // Labels, LED patterns and new variables aren't quoted. The text of LCDW should be.
        if (!allowed || arguments[0].value == FUNCTION_LCDW) {
            scriptError("Unknown %s \"%s\"", index == 0 ? "function or variable" : "variable or operator", text);
        }
    } else if (length < 2 || text[length - 1] != '\"') {
        scriptError("Missing \" at the end of the text");
    } else if (index == 0) {
        scriptError("Line doesn't start with a function or a variable");
    } else if (!allowed) {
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
    } else if (!arguments[2].exist || arguments[2].type == ARGTYPE_OPERATOR) {
        scriptError("Expected a value after =");
    } else if (arguments[2].type != ARGTYPE_FUNCTION && arguments[3].exist) {
        if (arguments[3].type != ARGTYPE_OPERATOR || arguments[3].value < OPTYPE_PLUS || !arguments[4].exist || arguments[4].type == ARGTYPE_OPERATOR) {
            scriptError("Improper calculation");
        } else if ((arguments[3].value == OPTYPE_DIVIDE || arguments[3].value == OPTYPE_MOD) && arguments[4].type == ARGTYPE_NUMERIC && arguments[4].value == 0) {
            scriptError("Division by zero");
        }
    }
}

// Argument 0 is either a function or a variable.
// Returns false to stop the script, if there is a text or an unknown name where a value is needed.
static bool parseArguments(ScriptState* state, const char* line) {
    Argument* arguments = state->arguments;
    int       start[MAXARGUMENTS], length[MAXARGUMENTS];
    int       count = 0, position = 0;

    while (count < MAXARGUMENTS && line[position] != '\0') {
        start[count] = position++;
        while (checkEndOfArgument(line, position)) {
            position++;
        }
        length[count] = position - start[count];
        count++;
        while (line[position] == '(' || line[position] == ',' || line[position] == ')') {
            position++;
        }
    }
    if (CHECK_ONLY && line[position] != '\0') {
        scriptError("Too many values, the end of the line is ignored");
    }

    for (int i = 0; i < count; i++) {
        char text[MAXINSTRUCTIONLENGTH]; // An argument can be as long as the line
        strncpy(text, &line[start[i]], length[i]);
        text[length[i]]    = '\0';
        arguments[i].exist = true;
        arguments[i].type  = decodeArgument(text, &arguments[i].value, &arguments[i].text, &state->variables);
        if (arguments[i].type == ARGTYPE_STRING) {
            if (CHECK_ONLY) {
                checkText(arguments, i, text);
            } else if (!isTextAllowed(arguments, i)) {
                return false;
            }
        }
    }
    if (CHECK_ONLY) {
        checkAssignment(arguments);
    }
    return true;
}

// position is the one after the line of the function: FUNCTION_IF, FUNCTION_ELSE or FUNCTION_ENDIF.
// If there is none, it's the last one of the list.
static ifStatementEntry* findIfStatement(const _ifStatementList* list, ScriptFunction function, int position) {
    for (ifStatementEntry* entry = list->first; entry != NULL; entry = entry->next) {
        if ((function == FUNCTION_IF && entry->ifPosition == position) ||
            (function == FUNCTION_ELSE && entry->elsePosition == position) ||
            (function == FUNCTION_ENDIF && entry->endifPosition == position)) {
            return entry;
        }
    }
    return list->last;
}

// The functions below return false to stop the script

static bool runIf(ScriptState* state, int index) {
    const Argument* arguments = &state->arguments[index];

    if (index > 1 || !arguments[1].exist || !arguments[2].exist || !arguments[3].exist) {
        scriptError("Improper IF, expected IF(value == value)");
        return CHECK_ONLY;
    }
    if (CHECK_ONLY && (arguments[2].type != ARGTYPE_OPERATOR || arguments[2].value > OPTYPE_LOWER_EQ)) {
        scriptError("Improper comparison in IF");
    }

    ifStatementEntry* entry = findIfStatement(&state->ifStatements, FUNCTION_IF, state->position);
    if (entry == NULL) {
        return false;
    }
    entry->validAssertion = ifFunction(arguments[1].value, arguments[2].value, arguments[3].value);
    if (!CHECK_ONLY && !entry->validAssertion) {
        // Without an ENDIF, -1 is after the end of the file
        state->position = entry->elsePosition != -1 ? entry->elsePosition : entry->endifPosition;
    }
    return true;
}

// The IF was true, its ELSE is skipped
static bool runElse(ScriptState* state) {
    const ifStatementEntry* entry = findIfStatement(&state->ifStatements, FUNCTION_ELSE, state->position);

    if (entry == NULL) {
        return false;
    }
    if (entry->validAssertion) {
        state->position = entry->endifPosition;
    }
    return true;
}

static bool runEndif(ScriptState* state) {
    ifStatementEntry* entry = findIfStatement(&state->ifStatements, FUNCTION_ENDIF, state->position);

    if (entry == NULL) {
        return false;
    }
    entry->validAssertion = false;
    return true;
}

static void runGoto(ScriptState* state, int index) {
    const char* name = state->arguments[1].text;

    if (index != 0 || name == NULL) {
        scriptError("Improper GOTO, expected GOTO label");
        return;
    }
    for (const labelEntry* label = state->labels.first; label != NULL; label = label->next) {
        if (!strcmp(name, label->name)) {
            if (!CHECK_ONLY) {
                state->position = label->stringPos;
            }
            return;
        }
    }
    scriptError("Label \"%s\" not found", name);
}

static bool runVar(ScriptState* state, int index) {
    const Argument* arguments = state->arguments;

    if (index != 0 || arguments[1].text == NULL) {
        scriptError("Improper VAR, expected VAR name or VAR name = value");
        return CHECK_ONLY;
    }
    variableFunction(arguments[1].text, arguments[3].exist ? arguments[3].value : 0, &state->variables, false);
    if (CHECK_ONLY && arguments[2].exist &&
        (arguments[2].type != ARGTYPE_OPERATOR || arguments[2].value != OPTYPE_EQ || !arguments[3].exist || arguments[3].type == ARGTYPE_OPERATOR || arguments[4].exist)) {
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

    if (state->arguments[0].type != ARGTYPE_VARIABLE || !state->arguments[1].exist) {
        scriptError("Improper XPAD, expected variable = XPAD() or variable = XPAD(button)");
        return;
    }

    if (!button->exist) { // Any button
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
        return CHECK_ONLY || runElse(state); // Already checked by parseFileForIFStatements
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
        if (arguments[1].text != NULL) {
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

// The accumulator has what is on the right of value
static bool calculate(ScriptState* state, int value) {
    if (!state->accumulatorInUse) {
        setAccumulator(state, value);
        return true;
    }

    switch (state->pendingOperator) {
    case OPTYPE_PLUS:
        state->accumulator += value;
        break;
    case OPTYPE_MINUS:
        state->accumulator = value - state->accumulator;
        break;
    case OPTYPE_MULT:
        state->accumulator *= value;
        break;
    case OPTYPE_DIVIDE:
    case OPTYPE_MOD:
        if (state->accumulator == 0) { // The CPU exception would hang the console
            return CHECK_ONLY;
        }
        state->accumulator = state->pendingOperator == OPTYPE_DIVIDE ? value / state->accumulator : value % state->accumulator;
        break;
    case OPTYPE_SHIFTUP:
        state->accumulator = value << state->accumulator;
        break;
    case OPTYPE_SHIFTDOWN:
        state->accumulator = value >> state->accumulator;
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
                keepRunning = updateVariable(arguments[0].text, state->accumulator, &state->variables);
            }
        } else if (isValue(&arguments[i])) {
            keepRunning = calculate(state, arguments[i].value);
        }

        if (!keepRunning) {
            return false;
        }
    }
    return true;
}

static bool runLine(ScriptState* state) {
    char           line[MAXINSTRUCTIONLENGTH];
    const uint8_t* text   = &state->file[state->position];
    int            length = 0;

    while (state->position + length < state->fileSize && text[length] != '\n' && length < MAXINSTRUCTIONLENGTH) {
        length++;
    }
    checkedLine(state->position);
    state->position += length + 1; // IF, ELSE and GOTO change it to run another line

    if (text[0] == '$') { // Label
        return true;
    }
    if (length >= MAXINSTRUCTIONLENGTH) {
        scriptError("Line is too long, the limit is %d characters without the spaces", MAXINSTRUCTIONLENGTH - 1);
        return CHECK_ONLY;
    }
    if (emergencyEscape()) {
        return false;
    }

    strncpy(line, (const char*)text, length);
    line[length] = '\0';
    clearArguments(state->arguments);
    return parseArguments(state, line) && runArguments(state);
}

void runScript(uint8_t* file, uint32_t fileSize, int paramCount, int* param) {
    ScriptState state;

    memset(&state, 0, sizeof(state));
    state.file        = file;
    state.fileSize    = fileSize;
    stringDeclaration = false;

    addVariables(&state.variables, paramCount, param);
    parseFileForLabels(file, fileSize, &state.labels);
    if (parseFileForIFStatements(file, fileSize, &state.ifStatements)) {
        while (state.position < fileSize && cromwellLoop() && runLine(&state))
            ;
    }

    freeScriptState(&state);
}

static bool ifFunction(int param1, uint8_t op, int param2) {
    switch (op) {
    case OPTYPE_EQ_EQ: //==
        return (param1 == param2);
        break;
    case OPTYPE_NOT_EQ: //!=
        return (param1 != param2);
        break;
    case OPTYPE_GREATER: //>
        return (param1 > param2);
        break;
    case OPTYPE_LOWER: //<
        return (param1 < param2);
        break;
    case OPTYPE_GREATER_EQ: //>=
        return (param1 >= param2);
        break;
    case OPTYPE_LOWER_EQ: //<=
        return (param1 <= param2);
        break;
    default:
        break;
    }
    return false;
}


bool variableFunction(const char* name, int initValue, _variableList* variableList, bool readOnly) {
    variableEntry* newEntry;
    int            i;

    if (variableList->first == NULL) { // No entry in list yet
        newEntry            = (variableEntry*)malloc(sizeof(variableEntry));
        variableList->first = newEntry;
        newEntry->previous  = NULL;
    } else {
        // Check that requested variable declaration's name is not already used.
        newEntry = variableList->first;
        for (i = 0; i < variableList->count; i++) {
            if (!strcmp(newEntry->name, name)) {
                return false;
            }
            if (newEntry->next != NULL) {
                newEntry = newEntry->next;
            }
        }
        newEntry                 = (variableEntry*)malloc(sizeof(variableEntry));
        variableList->last->next = newEntry;           // Last entry already in list gets to point to this new entry.
        newEntry->previous       = variableList->last; // New entry is now the last one.
    }
    newEntry->next  = NULL;
    newEntry->value = initValue;
    newEntry->name  = (char*)malloc(strlen(name) + 1);
    if (newEntry->name == NULL) {
        return false;
    }
    strcpy(newEntry->name, name);
    newEntry->readOnly = readOnly;

    variableList->last = newEntry;
    variableList->count += 1;

    return true;
}

static void parseFileForLabels(uint8_t* file, uint32_t fileSize, _labelList* labelList) {
    int  stringStartPtr = 0, stringStopPtr = 0, lineLength;
    char compareBuf[100];
    while (stringStopPtr < fileSize) {                                    // We stay in file
        while (stringStopPtr < fileSize && file[stringStopPtr] != '\n') { // While we don't hit a new line and still in file
            stringStopPtr++;                                              // Move on to next character in file.
        }
        checkedLine(stringStartPtr);
        if (file[stringStartPtr] == '$') { // Label identifier detected
            // stringStartPtr is now a beginning of the line and stringStopPtr is at the end of it.
            // Copy line in compareBuf.
            lineLength = stringStopPtr - stringStartPtr;
            if (lineLength > sizeof(compareBuf) - 1) {
                lineLength = sizeof(compareBuf) - 1;
            }
            strncpy(compareBuf, (char*)&file[stringStartPtr], lineLength);
            // Manually append terminating character at the end of the string
            compareBuf[lineLength] = '\0';

            if (compareBuf[0] == '$') { // Label detected.
                addNewLabel(labelList, compareBuf, stringStartPtr);
            }
        }
        stringStartPtr = ++stringStopPtr; // Prepare to move on to next line.
    }
}

static bool parseFileForIFStatements(uint8_t* file, uint32_t fileSize, _ifStatementList* ifStatementList) {
    int               stringStartPtr = 0, stringStopPtr = 0, stringTempPtr;
    char              compareBuf[7]; // 6 characters + terminator
    ifStatementEntry* newEntry;
    while (stringStopPtr < fileSize) {                                    // We stay in file
        while (stringStopPtr < fileSize && file[stringStopPtr] != '\n') { // While we don't hit a new line and still in file
            stringStopPtr++;                                              // Move on to next character in file.
        }
        checkedLine(stringStartPtr);
        stringTempPtr = stringStartPtr;
        while (file[stringTempPtr] != '(' && file[stringTempPtr] != '\n' && file[stringTempPtr] != '\0' && stringTempPtr < (stringStartPtr + 6)) {
            stringTempPtr += 1;
        }
        if ((stringTempPtr - stringStartPtr) >= 2) { // Detected something on this line.
            // stringStartPtr is now a beginning of the line and stringStopPtr is at the end of it.
            // Copy necessary text in compareBuf.
            strncpy(compareBuf, (char*)&file[stringStartPtr], stringTempPtr - stringStartPtr);
            // Manually append terminating character at the end of the string
            compareBuf[stringTempPtr - stringStartPtr] = '\0';
            stringStartPtr                             = ++stringStopPtr; // Prepare to move on to next line.

            // Search for either IF ELSE or ENDIF strings.
            if (!strcmp(compareBuf, "IF")) {
                newEntry                 = (ifStatementEntry*)malloc(sizeof(ifStatementEntry));
                newEntry->ifPosition     = stringStopPtr;         // Cursor position of line below IF statement
                newEntry->elsePosition   = -1;                    // Not found yet
                newEntry->endifPosition  = -1;                    // Not found yet
                newEntry->validAssertion = false;                 // Only useful for runtime
                newEntry->next           = NULL;                  // It's the last entry
                newEntry->previous       = ifStatementList->last; // Fill be set to NULL for first entry anyway.
                if (ifStatementList->first == NULL) {             // This is the first entry in the list
                    ifStatementList->first = newEntry;
                } else {
                    ifStatementList->last->next = newEntry;
                }
                ifStatementList->count += 1;
                ifStatementList->last = newEntry;
            } else if (!strcmp(compareBuf, "ELSE")) {
                newEntry = ifStatementList->last;
                // Same IF as the next ENDIF
                while (newEntry != NULL && newEntry->endifPosition != -1) {
                    newEntry = newEntry->previous;
                }
                if (newEntry == NULL || newEntry->elsePosition != -1) { // Lonesome ELSE statement that isn't linked to any IF statement
                    scriptError("ELSE without IF");
                    if (CHECK_ONLY) {
                        continue;
                    }
                    return false;
                }
                newEntry->elsePosition = stringStopPtr;
            } else if (!strcmp(compareBuf, "ENDIF")) {
                newEntry = ifStatementList->last;
                while (newEntry != NULL && newEntry->endifPosition != -1) {
                    newEntry = newEntry->previous;
                }
                if (newEntry == NULL) { // Lonesome ENDIF statement that isn't linked to any IF statement
                    scriptError("ENDIF without IF");
                    if (CHECK_ONLY) {
                        continue;
                    }
                    return false;
                }
                newEntry->endifPosition = stringStopPtr;
            }
        } else {
            stringStartPtr = ++stringStopPtr; // Prepare to move on to next line.
        }
    }

    if (CHECK_ONLY) {
        for (newEntry = ifStatementList->first; newEntry != NULL; newEntry = newEntry->next) {
            if (newEntry->endifPosition == -1) {
                checkedLine(newEntry->ifPosition - 1);
                scriptError("IF without ENDIF");
            }
        }
    }
    return true;
}

static void addNewLabel(struct _labelList* labelList, char* compareBuf, int position) {
    int         tempPtr = 1; // Start checking after '$' character
    labelEntry* newLabelEntry;
    while (compareBuf[tempPtr] != '\0' && tempPtr < 100) {
        tempPtr += 1;
    }
    if (tempPtr >= 2) { // There was at least one character after the '$' so we have a label.
        newLabelEntry = (labelEntry*)malloc(sizeof(labelEntry));
        if (labelList->count == 0) { // First entry in list
            labelList->first        = newLabelEntry;
            newLabelEntry->previous = NULL;
        } else {
            labelList->last->next   = newLabelEntry;   // Last entry already in list gets to point to this new entry.
            newLabelEntry->previous = labelList->last; // New entry is now the last one.
        }
        newLabelEntry->next      = NULL;
        newLabelEntry->stringPos = position;               // Place position of next line.
        newLabelEntry->name      = (char*)malloc(tempPtr); // is +1 because of terminating character.
        strncpy(newLabelEntry->name, &compareBuf[1], tempPtr - 1);
        newLabelEntry->name[tempPtr - 1] = '\0';

        labelList->last                  = newLabelEntry;
        labelList->count += 1;

        if (CHECK_ONLY) {
            for (labelEntry* other = labelList->first; other != newLabelEntry; other = other->next) {
                if (!strcmp(other->name, newLabelEntry->name)) {
                    scriptError("Label \"%s\" already exists, GOTO goes to the first one", other->name);
                }
            }
        }
    } else {
        scriptError("Label without a name");
    }
}

bool checkEndOfArgument(const char* compareBuf, int position) {

    // For string declaration, which must be in " "
    if (position >= 1) {
        if (compareBuf[position - 1] == '\"' && compareBuf[position] != '\0' && !stringDeclaration) {
            stringDeclaration = true;
            return true;
        }

        if ((compareBuf[position - 1] == '\"' || compareBuf[position] == '\0') && stringDeclaration) {
            stringDeclaration = false;
            return false;
        }

        // Still in text string
        if (stringDeclaration) {
            return true;
        }
    }
    stringDeclaration = false;

    // Start by easy cases where it's clear we're at the end of an argument
    if (compareBuf[position] == '\0') {
        return false;
    }
    if (compareBuf[position] == '(') {
        return false;
    }
    if (compareBuf[position] == '#') {
        return false;
    }
    if (compareBuf[position] == ')') {
        return false;
    }
    if (compareBuf[position] == ',') {
        return false;
    }

    // Single character operators.
    if (compareBuf[position] == '+' || compareBuf[position] == '-' || compareBuf[position] == '*' || compareBuf[position] == '/' || compareBuf[position] == '%') {
        return false;
    }

    // Cases where there is not space between operator and preceding argument
    if (position >= 1) {
        if (compareBuf[position] == '!') {
            return false;
        }
        if (compareBuf[position] == '>' && compareBuf[position - 1] != '>') {
            return false;
        }
        if (compareBuf[position] == '<' && compareBuf[position - 1] != '<') {
            return false;
        }
        if (compareBuf[position] == '=' && compareBuf[position - 1] != '=' && compareBuf[position - 1] != '!' && compareBuf[position - 1] != '>' && compareBuf[position - 1] != '<') {
            return false;
        }
    }


    if (position >= 2) {
        if ((compareBuf[position - 2] == '>' && compareBuf[position - 1] == '>') || (compareBuf[position - 2] == '<' && compareBuf[position - 1] == '<')) {
            return false;
        }
    }

    // Minus sign of a number, when there is nothing to subtract from
    if (position >= 2 && compareBuf[position - 1] == '-' && compareBuf[position] >= '0' && compareBuf[position] <= '9' &&
        strchr("=<>+-*/%(,", compareBuf[position - 2]) != NULL) {
        return true;
    }

    // Cases where there is not space between operator and following argument
    if (position >= 1) {
        if (compareBuf[position - 1] == '+' || compareBuf[position - 1] == '-' || compareBuf[position - 1] == '*' || compareBuf[position - 1] == '/' || compareBuf[position - 1] == '%') {
            return false;
        }

        if (compareBuf[position - 1] == '=' && compareBuf[position] != '=') {
            return false;
        }

        if (compareBuf[position - 1] == '>' && compareBuf[position] != '=' && compareBuf[position] != '>') {
            return false;
        }

        if (compareBuf[position - 1] == '<' && compareBuf[position] != '=' && compareBuf[position] != '<') {
            return false;
        }
    }

    if (position == 3) {
        if (compareBuf[position - 3] == 'V' && compareBuf[position - 2] == 'A' && compareBuf[position - 1] == 'R') {
            return false;
        }
    }
    if (position == 4) {
        if (compareBuf[position - 4] == 'G' && compareBuf[position - 3] == 'O' && compareBuf[position - 2] == 'T' && compareBuf[position - 1] == 'O') {
            return false;
        }
    }

    return true;
}

// Function return indicates what type of argument this is.
static ArgumentType decodeArgument(char* inputArg, int* outNum, char** string, _variableList* variableList) {
    int            i;
    bool           operatorDetected = false;
    variableEntry* tempVariableEntry;

    for (i = 0; i < NBFUNCTIONCALLS; i++) {
        if (!strcmp(inputArg, functionCallList[i])) {
            // Found a matching function
            *outNum = i;
            *string = functionCallList[i];
            return ARGTYPE_FUNCTION;
        }
    }

    // Check for operators
    if (!strcmp(inputArg, "==")) {
        *outNum          = OPTYPE_EQ_EQ;
        operatorDetected = true;
    }
    if (!strcmp(inputArg, "!=")) {
        *outNum          = OPTYPE_NOT_EQ;
        operatorDetected = true;
    }
    if (!strcmp(inputArg, ">")) {
        *outNum          = OPTYPE_GREATER;
        operatorDetected = true;
    }
    if (!strcmp(inputArg, "<")) {
        *outNum          = OPTYPE_LOWER;
        operatorDetected = true;
    }
    if (!strcmp(inputArg, ">=")) {
        *outNum          = OPTYPE_GREATER_EQ;
        operatorDetected = true;
    }
    if (!strcmp(inputArg, "<=")) {
        *outNum          = OPTYPE_LOWER_EQ;
        operatorDetected = true;
    }
    if (!strcmp(inputArg, "=")) {
        *outNum          = OPTYPE_EQ;
        operatorDetected = true;
    }
    if (!strcmp(inputArg, "+")) {
        *outNum          = OPTYPE_PLUS;
        operatorDetected = true;
    }
    if (!strcmp(inputArg, "-")) {
        *outNum          = OPTYPE_MINUS;
        operatorDetected = true;
    }
    if (!strcmp(inputArg, "*")) {
        *outNum          = OPTYPE_MULT;
        operatorDetected = true;
    }
    if (!strcmp(inputArg, "/")) {
        *outNum          = OPTYPE_DIVIDE;
        operatorDetected = true;
    }
    if (!strcmp(inputArg, "%")) {
        *outNum          = OPTYPE_MOD;
        operatorDetected = true;
    }
    if (!strcmp(inputArg, "<<")) {
        *outNum          = OPTYPE_SHIFTUP;
        operatorDetected = true;
    }
    if (!strcmp(inputArg, ">>")) {
        *outNum          = OPTYPE_SHIFTDOWN;
        operatorDetected = true;
    }

    if (operatorDetected) {
        return ARGTYPE_OPERATOR;
    }


    if (inputArg[0] != '\"') {
        tempVariableEntry = variableList->first;
        for (i = 0; i < variableList->count; i++) {
            if (!strcmp(tempVariableEntry->name, inputArg)) {
                *outNum = tempVariableEntry->value;
                *string = tempVariableEntry->name;
                return ARGTYPE_VARIABLE;
            }
            if (tempVariableEntry->next != NULL) {
                tempVariableEntry = tempVariableEntry->next;
            } else {
                break;
            }
        }
        // Is it a number?
        if ((inputArg[0] >= '0' && inputArg[0] <= '9') || (inputArg[0] == '0' && inputArg[1] == 'x') || (inputArg[0] == '-')) {
            *outNum = strtol(inputArg, NULL, 0);
            return ARGTYPE_NUMERIC;
        }
        i = 0;
    } else {                             // Arg starts with "\""
        i = inputArg[1] != '\0' ? 2 : 1; // Skip both leading and ending "\""
    }

    // Must be string.
    i       = strlen(inputArg) - i;
    *string = (char*)malloc(i + 1);
    strncpy(*string, inputArg[0] == '\"' ? &inputArg[1] : inputArg, i);
    *(*string + i) = '\0';

    return ARGTYPE_STRING;
}

bool updateVariable(char* name, int value, _variableList* variableList) {
    variableEntry* currentEntry = variableList->first;
    int            i;

    for (i = 0; i < variableList->count; i++) {
        if (!strcmp(currentEntry->name, name)) {
            if (!(currentEntry->readOnly)) {
                currentEntry->value = value;
            }
            break;
        }
        if (currentEntry->next != NULL) {
            currentEntry = currentEntry->next;
        } else {
            return false;
        }
    }
    return true;
}

// Remove comments and spaces. file is replaced by a new buffer. Returns its size, or 0 if there is nothing to run.
int trimScript(uint8_t** file, uint32_t fileSize) {
    int  newSize = 0, stringStartPtr = 0, stringStopPtr = 0;
    bool CRdetected;
    bool insideTextString;

    int  linePtr, tempPtr;

    // Linked list of individual lines of text without space,
    // terminating with either new line character or terminating character for last line.
    typedef struct segment {
        char            lineBuf[MAXINSTRUCTIONLENGTH + 1];
        struct segment* nextSegment;
    } segment;

    segment* firstSegment   = NULL;
    segment* currentSegment = NULL;


    while (stringStopPtr < fileSize) {                                       // We stay in file
        while (stringStopPtr < fileSize && (*file)[stringStopPtr] != '\n') { // While we don't hit a new line and still in file
            stringStopPtr++;                                                 // Move on to next character in file.
        }
        while (stringStartPtr < stringStopPtr && ((*file)[stringStartPtr] == ' ' || (*file)[stringStartPtr] == '\t')) { // Skip leading spaces for indentation;
            stringStartPtr++;
        }
        if (stringStartPtr == stringStopPtr || (*file)[stringStartPtr] == '#') { // This is a comment or empty line

            stringStartPtr = ++stringStopPtr; // Prepare to move on to next line.
            continue;
        }

        CRdetected          = (*file)[stringStopPtr - 1] == '\r' ? 1 : 0; // Dos formatted line?
        linePtr             = stringStartPtr;

        // We now have a complete line, that is not a comment, without leading space or tab and Carriage return character marked if present.
        // We need to remove all space characters

        segment* newSegment = (segment*)malloc(sizeof(segment));
        if (newSegment == NULL) {
            goto freeSegments; // Too many lines, newSize is still 0
        }
        newSegment->nextSegment = NULL;
        if (firstSegment != NULL) {
            currentSegment->nextSegment = newSegment;
        } else {
            firstSegment = newSegment;
        }
        currentSegment   = newSegment;

        // It's a new line
        tempPtr          = 0;
        insideTextString = false;
        // While we don't hit end of line or comment identifier
        // Lines of MAXINSTRUCTIONLENGTH characters and up are refused by runScript, no need to keep the rest.
        while (linePtr < (stringStopPtr - CRdetected) && (*file)[linePtr] != '#' && tempPtr < MAXINSTRUCTIONLENGTH) {
            if ((*file)[linePtr] == '\"') {
                insideTextString = !insideTextString;
            }
            if (((*file)[linePtr] != ' ' && (*file)[linePtr] != '\t') || insideTextString) {
                if ((*file)[linePtr] == '\t' && insideTextString) {
                    currentSegment->lineBuf[tempPtr] = ' ';
                } else {
                    // Copy into list element character by character as long as it's not a space.
                    currentSegment->lineBuf[tempPtr] = (*file)[linePtr];
                }
                tempPtr += 1;
            }
            linePtr += 1;
        }
        // Append at end of new line
        currentSegment->lineBuf[tempPtr] = '\n';
        // Move on to new line in the original buffer.
        stringStartPtr                   = ++stringStopPtr;
    }

    // Nothing but comments and empty lines
    if (firstSegment == NULL) {
        return 0;
    }

    // All lines of the files have been copied in linked list
    tempPtr = 0;
    // currentSegment points to last line
    while (currentSegment->lineBuf[tempPtr] != '\n') {
        tempPtr += 1;
    }
    // We replace new line character by terminating.
    currentSegment->lineBuf[tempPtr] = '\0';
    // Move back to start of list
    currentSegment                   = firstSegment;
    // Count required bytes for new buffer by counting every character of every element in the list
    while (currentSegment != NULL) {
        tempPtr = 0;
        while (currentSegment->lineBuf[tempPtr] != '\n' && currentSegment->lineBuf[tempPtr] != '\0') {
            tempPtr += 1;
        }
        newSize += (tempPtr + 1);
        currentSegment = currentSegment->nextSegment;
    }

    // we know the new size of the buffer.
    free(*file);
    *file = (uint8_t*)malloc(newSize);
    if (*file == NULL) {
        newSize = 0;
        goto freeSegments;
    }

    // Move back to the start of the list.
    currentSegment = firstSegment;
    tempPtr        = 0;
    // Copy every line of every element of the list in the new buffer.
    while (currentSegment != NULL) {
        linePtr = 0;
        while (currentSegment->lineBuf[linePtr] != '\n' && currentSegment->lineBuf[linePtr] != '\0') {
            (*file)[tempPtr] = currentSegment->lineBuf[linePtr];
            linePtr += 1;
            tempPtr += 1;
        }
        (*file)[tempPtr] = currentSegment->lineBuf[linePtr];
        tempPtr += 1;
        currentSegment = currentSegment->nextSegment;
    }

freeSegments:
    currentSegment = firstSegment;
    // Delete malloc list elements
    while (currentSegment != NULL) {
        firstSegment   = currentSegment;
        currentSegment = currentSegment->nextSegment;
        free(firstSegment);
    }

    return newSize;
}
