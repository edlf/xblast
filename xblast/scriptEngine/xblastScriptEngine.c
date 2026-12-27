/*
 *
 *  Created on: Jan 14, 2015
 *      Author: bennydiamond
 */

#ifdef SCRIPTCHECKER
#include "functionsAccessor.h"
#include "wrapper.h"
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#else
#include "MenuActions.h"
#include "boot.h"
#include "lib/LPCMod/BootLCD.h"
#include "lib/cromwell/cromSystem.h"
#include "lpcmod_v1.h"
#include "stdlib.h"
#include "string.h"
#include "xblast/settings/xblastSettingsDefs.h"
#include "xblastScriptEngine.h"

// Only the PC script checker reports errors. It goes through all the lines once, without following IF, GOTO and END.
#define CHECK_ONLY false
#define checkedLine(position)
#define scriptError(...)
#endif
#include "functionsAccessor.h"


#define ARGTYPE_UNKNOWN  -1
#define ARGTYPE_FUNCTION 0
#define ARGTYPE_OPERATOR 1
#define ARGTYPE_VARIABLE 2
#define ARGTYPE_NUMERIC  3
#define ARGTYPE_STRING   4

#define ARGTYPE_UNKNOWN  -1
#define ARGTYPE_FUNCTION 0
#define ARGTYPE_OPERATOR 1
#define ARGTYPE_VARIABLE 2
#define ARGTYPE_NUMERIC  3

#define OPTYPE_EQ_EQ     0
#define OPTYPE_NOT_EQ    1
#define ARGTYPE_UNKNOWN  -1
#define ARGTYPE_FUNCTION 0
#define ARGTYPE_OPERATOR 1
#define ARGTYPE_VARIABLE 2
#define ARGTYPE_NUMERIC  3

#define OPTYPE_EQ_EQ      0
#define OPTYPE_NOT_EQ     1
#define OPTYPE_GREATER    2
#define OPTYPE_LOWER      3
#define OPTYPE_GREATER_EQ 4
#define OPTYPE_LOWER_EQ   5
#define OPTYPE_EQ         6
#define OPTYPE_PLUS       7
#define OPTYPE_MINUS      8
#define OPTYPE_MULT       9
#define OPTYPE_DIVIDE     10
#define OPTYPE_MOD        11
#define OPTYPE_SHIFTUP    12
#define OPTYPE_SHIFTDOWN  13

#define FUNCTION_IF    0
#define FUNCTION_ELSE  1
#define FUNCTION_ENDIF 2
#define FUNCTION_GOTO  3
#define FUNCTION_GPI   4
#define FUNCTION_GPO   5
#define FUNCTION_WAIT  6
#define FUNCTION_BOOT  7
#define FUNCTION_FAN   8
#define FUNCTION_LED   9
#define FUNCTION_LCDW  10
#define FUNCTION_LCDC  11
#define FUNCTION_LCDR  12
#define FUNCTION_LCDB  13
#define FUNCTION_LCDP  14
#define FUNCTION_VAR   15
#define FUNCTION_SPIR  16
#define FUNCTION_SPIW  17
#define FUNCTION_XPAD  18
#define FUNCTION_END   19

#define NBFUNCTIONCALLS 20


typedef struct variableEntry {
    struct variableEntry *previous;
    struct variableEntry *next;
    int                   value;
    char                 *name;
    bool                  readOnly;
} variableEntry;

typedef struct _variableList {
    int            count;
    variableEntry *first;
    variableEntry *last;
} _variableList;

typedef struct labelEntry {
    struct labelEntry *previous;
    struct labelEntry *next;
    int                stringPos;
    char              *name;
} labelEntry;

typedef struct _labelList {
    int         count;
    labelEntry *first;
    labelEntry *last;
} _labelList;

typedef struct ifStatementEntry {
    int                      ifPosition;
    int                      elsePosition;
    int                      endifPosition;
    bool                     validAssertion;
    struct ifStatementEntry *next;
    struct ifStatementEntry *previous;
} ifStatementEntry;

typedef struct _ifStatementList {
    int               count;
    ifStatementEntry *first;
    ifStatementEntry *last;
} _ifStatementList;

bool        stringDeclaration;

static bool ifFunction(int param1, unsigned char op, int param2);
static bool variableFunction(char *name, int initValue, _variableList *variableList, bool readOnly);
static bool checkEndOfArgument(char *compareBuf, int position);
static bool updateVariable(char *name, int value, _variableList *variableList);


char       *functionCallList[NBFUNCTIONCALLS] = {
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


void parseFileForLabels(unsigned char *file, unsigned int fileSize, _labelList *labelList);
void addNewLabel(struct _labelList *labelList, char *compareBuf, int position);
bool parseFileForIFStatements(unsigned char *file, unsigned int fileSize, _ifStatementList *ifStatementList);
int  decodeArgument(char *inputArg, int *outNum, char **string, _variableList *variableList);

void runScript(unsigned char *file, unsigned int fileSize, int paramCount, int *param) {
    int               i, j;
    int               arithAccumulator = 0;
    bool              accumulatorInUse;
    int               arithOpInLine;
    _labelList        labelList;
    labelEntry       *labelEntry = NULL;

    _variableList     variableList;
    variableEntry    *currentEntry = NULL;

    _ifStatementList  ifStatementList;
    ifStatementEntry *ifEntry        = NULL;


    int               stringStartPtr = 0, stringStopPtr = 0, tempPtr, tempCounter;
    int               argStartPtr[5], argEndPtr[5];
    struct {
        bool          exist;
        unsigned char type;
        int           value;
        char         *text;
    } argumentList[5];
#define MAXINSTRUCTIONLENGTH 100
    char compareBuf[MAXINSTRUCTIONLENGTH]; // 100 character long seems acceptable
    char tempBuf[MAXINSTRUCTIONLENGTH];    // An argument can be as long as the line

    for (i = 0; i < 5; i++) {
        argumentList[i].exist = false;
        argumentList[i].text  = NULL;
        argumentList[i].type  = ARGTYPE_UNKNOWN;
        argumentList[i].value = 0;
    }
    stringDeclaration  = false;

    variableList.count = 0;
    variableList.first = NULL;
    variableList.last  = NULL;
    // Add parameters passed in runScript function call as variables.
    for (i = 0; i < paramCount; i++) {
        sprintf(tempBuf, "_param%u", i);
        variableFunction(tempBuf, param[i], &variableList, false);
    }
    variableFunction("BNK512", BNK512, &variableList, true);
    variableFunction("BNK256", BNK256, &variableList, true);
    variableFunction("BNKOS", BNKOS, &variableList, true);
    variableFunction("BNKFULLTSOP", BNKFULLTSOP, &variableList, true);
    variableFunction("BNKTSOPSPLIT0", BNKTSOPSPLIT0, &variableList, true);
    variableFunction("BNKTSOPSPLIT1", BNKTSOPSPLIT1, &variableList, true);

    variableFunction("xpadA", TRIGGER_XPAD_KEY_A + 1, &variableList, true);
    variableFunction("xpadB", TRIGGER_XPAD_KEY_B + 1, &variableList, true);
    variableFunction("xpadX", TRIGGER_XPAD_KEY_X + 1, &variableList, true);
    variableFunction("xpadY", TRIGGER_XPAD_KEY_Y + 1, &variableList, true);
    variableFunction("xpadBl", TRIGGER_XPAD_KEY_BLACK + 1, &variableList, true);
    variableFunction("xpadW", TRIGGER_XPAD_KEY_WHITE + 1, &variableList, true);


    labelList.count       = 0;
    labelList.first       = NULL;
    labelList.last        = NULL;
    ifStatementList.count = 0;
    ifStatementList.first = NULL;
    ifStatementList.last  = NULL;

    // Parse for labels first
    // Put all found in labelList
    parseFileForLabels(file, fileSize, &labelList);

    if (!parseFileForIFStatements(file, fileSize, &ifStatementList)) {
        goto endExecution;
    }

    while (stringStopPtr < fileSize && cromwellLoop()) { // We stay in file
        tempCounter = 0;
        while (stringStopPtr < fileSize && file[stringStopPtr] != '\n' && tempCounter < 100) { // While we don't hit a new line and still in file
            stringStopPtr++;                                                                   // Move on to next character in file.
            tempCounter += 1;                                                                  // Just a small precaution in case file is not well formatted.
        }

        checkedLine(stringStartPtr);
        if (file[stringStartPtr] == '$') {    // This is a label line
            stringStartPtr = ++stringStopPtr; // Prepare to move on to next line.
            continue;
        }
        // Calculate actual length of line.
        tempCounter = stringStopPtr - stringStartPtr;
        if (tempCounter >= MAXINSTRUCTIONLENGTH) {
            scriptError("Line is too long, the limit is %d characters without the spaces", MAXINSTRUCTIONLENGTH - 1);
            if (CHECK_ONLY) {
                stringStartPtr = ++stringStopPtr;
                continue;
            }
            goto endExecution;
        }
        // Copy line in compareBuf.
        strncpy(compareBuf, (char *)&file[stringStartPtr], tempCounter);
        // Manually append terminating character at the end of the string
        compareBuf[tempCounter] = '\0';
        // if(compareBuf[0] != '\0')
        //     printk("\n       %s", compareBuf); //debug, print the whole file line by line.

        stringStartPtr          = ++stringStopPtr; // Prepare to move on to next line.


        // Cleanup from last line
        for (i = 0; i < 5; i++) {
            argumentList[i].exist = false;
            if (argumentList[i].type == ARGTYPE_STRING) { // ARGTYPE_STRING indicates there has been a malloc
                free(argumentList[i].text);
                argumentList[i].text = NULL;
            }
            argumentList[i].type = ARGTYPE_UNKNOWN;
        }
        tempPtr = 0;

        // Emergency escape. Right after the last possible malloc have been freed.
        if (emergencyEscape()) { // white button
            goto endExecution;
        }

        // Parse arguments of current line. Up to a max of 5.
        for (i = 0; i < 5; i++) {
            if (compareBuf[tempPtr] != '\0' && tempPtr < 100) {
                argStartPtr[i] = tempPtr;
                tempPtr += 1;
                while (checkEndOfArgument(compareBuf, tempPtr)) { // argument parse
                    tempPtr += 1;
                }
                // Once out, were right after the argument.
                argEndPtr[i]          = tempPtr - 1;
                argumentList[i].exist = true;
                // Move to start of next argument. Skip '(' too.
                while ((compareBuf[tempPtr] == '(' || compareBuf[tempPtr] == ',' || compareBuf[tempPtr] == ')') && compareBuf[tempPtr] != '\0') {
                    tempPtr += 1;
                }
            } else {
                break;
            }
        }
        if (CHECK_ONLY && i == 5 && compareBuf[tempPtr] != '\0') {
            scriptError("Too many values, the end of the line is ignored");
        }

        // We parsed all 5 possible arguments of a line.
        // Argument 0 contains either a functionCall, a variable declaration or variable itself.
        // We'll start by checking if it's a functionCall.
        for (i = 0; i < 5; i++) {
            if (argumentList[i].exist) {
                strncpy(tempBuf, &compareBuf[argStartPtr[i]], argEndPtr[i] + 1 - argStartPtr[i]);
                tempBuf[argEndPtr[i] + 1 - argStartPtr[i]] = '\0';
                argumentList[i].text                       = NULL;
                argumentList[i].type                       = decodeArgument(tempBuf, &argumentList[i].value, &argumentList[i].text, &variableList);
                if (CHECK_ONLY && argumentList[i].type == ARGTYPE_STRING) {
                    const int  length    = strlen(tempBuf);
                    // Labels, LED patterns and new variables aren't quoted
                    const bool takesName = i == 1 && argumentList[0].type == ARGTYPE_FUNCTION &&
                                           (argumentList[0].value == FUNCTION_GOTO || argumentList[0].value == FUNCTION_LED || argumentList[0].value == FUNCTION_VAR);
                    if (tempBuf[0] == '\"') {
                        if (length < 2 || tempBuf[length - 1] != '\"') {
                            scriptError("Missing \" at the end of the text");
                        }
                    } else if (takesName == false) {
                        scriptError("Unknown %s \"%s\"", i == 0 ? "function or variable" : "variable or operator", tempBuf);
                    }
                }
            } else
                break;
        }

        if (CHECK_ONLY && argumentList[0].exist) {
            if (argumentList[0].type == ARGTYPE_NUMERIC || argumentList[0].type == ARGTYPE_OPERATOR) {
                scriptError("Line doesn't start with a function or a variable");
            } else if (argumentList[0].type == ARGTYPE_VARIABLE) {
                // variable = value, variable = value + value, or variable = function
                if (!argumentList[1].exist || argumentList[1].type != ARGTYPE_OPERATOR || argumentList[1].value != OPTYPE_EQ) {
                    scriptError("Expected = after the variable");
                } else if (!argumentList[2].exist || argumentList[2].type == ARGTYPE_OPERATOR) {
                    scriptError("Expected a value after =");
                } else if (argumentList[2].type != ARGTYPE_FUNCTION && argumentList[3].exist) {
                    if (argumentList[3].type != ARGTYPE_OPERATOR || argumentList[3].value < OPTYPE_PLUS || !argumentList[4].exist || argumentList[4].type == ARGTYPE_OPERATOR) {
                        scriptError("Improper calculation");
                    } else if ((argumentList[3].value == OPTYPE_DIVIDE || argumentList[3].value == OPTYPE_MOD) && argumentList[4].type == ARGTYPE_NUMERIC && argumentList[4].value == 0) {
                        scriptError("Division by zero");
                    }
                }
            }
        }

        // Reset for new line execution
        arithOpInLine    = -1;
        accumulatorInUse = false;

        for (i = 4; i >= 0; i--) {
            if (argumentList[i].exist) {
                if (argumentList[i].type == ARGTYPE_FUNCTION) { // positive match with a functionCall
                    switch (argumentList[i].value) {
                    case FUNCTION_IF:
                        if (i > 1 || !argumentList[i + 1].exist || !argumentList[i + 2].exist || !argumentList[i + 3].exist) {
                            scriptError("Improper IF, expected IF(value == value)");
                            if (CHECK_ONLY) {
                                break;
                            }
                            goto endExecution;
                        }
                        if (CHECK_ONLY && (argumentList[i + 2].type != ARGTYPE_OPERATOR || argumentList[i + 2].value > OPTYPE_LOWER_EQ)) {
                            scriptError("Improper comparison in IF");
                        }
                        ifEntry = ifStatementList.first;
                        for (j = 0; j < ifStatementList.count; j++) {
                            if (ifEntry->ifPosition == stringStartPtr) {
                                break;
                            } else {
                                if (ifEntry->next != NULL)
                                    ifEntry = ifEntry->next;
                            }
                        }
                        if (ifEntry == NULL) {
                            goto endExecution;
                        }
                        ifEntry->validAssertion = ifFunction(argumentList[i + 1].value, argumentList[i + 2].value, argumentList[i + 3].value); // Will be 1 if IF condition is valid.
                        if (!CHECK_ONLY && !ifEntry->validAssertion) {                                                                         // Condition in IF statement was not met
                            if (ifEntry->elsePosition != -1) {                                                                                 // There is a ELSE associated with this IF
                                stringStartPtr = ifEntry->elsePosition;                                                                        // Go there
                            } else {                                                                                                           // If there's not ELSE associated with IF
                                // Go to ENDIF
                                stringStartPtr = ifEntry->endifPosition;
                            }

                            stringStopPtr = stringStartPtr;
                        }


                        break;
                    case FUNCTION_ELSE:
                        if (CHECK_ONLY) {
                            break; // Already done by parseFileForIFStatements
                        }
                        ifEntry = ifStatementList.first;
                        for (j = 0; j < ifStatementList.count; j++) {
                            if (ifEntry->elsePosition == stringStartPtr) {
                                break;
                            } else {
                                if (ifEntry->next != NULL)
                                    ifEntry = ifEntry->next;
                            }
                        }
                        if (ifEntry == NULL) {
                            goto endExecution;
                        }
                        if (ifEntry->validAssertion) {
                            stringStartPtr = ifEntry->endifPosition; // Go to ENDIF
                            stringStopPtr  = stringStartPtr;
                        }
                        break;
                    case FUNCTION_ENDIF:
                        if (CHECK_ONLY) {
                            break; // Already done by parseFileForIFStatements
                        }
                        ifEntry = ifStatementList.first;
                        if (ifEntry == NULL) {
                            goto endExecution;
                        }
                        for (j = 0; j < ifStatementList.count; j++) {
                            if (ifEntry->endifPosition == stringStartPtr) {
                                break;
                            } else {
                                if (ifEntry->next != NULL)
                                    ifEntry = ifEntry->next;
                            }
                        }
                        ifEntry->validAssertion = false;
                        break;
                    case FUNCTION_GOTO:
                        if (i == 0 && argumentList[1].exist && argumentList[1].text != NULL) {
                            labelEntry = labelList.first;
                            for (j = 0; j < labelList.count; j++) {
                                if (!strcmp(argumentList[1].text, labelEntry->name)) {
                                    if (!CHECK_ONLY) {
                                        stringStartPtr = labelEntry->stringPos;
                                        stringStopPtr  = stringStartPtr;
                                    }
                                    break;
                                } else {
                                    if (labelEntry->next != NULL) {
                                        labelEntry = labelEntry->next;
                                    }
                                }
                            }
                            if (j == labelList.count) {
                                scriptError("Label \"%s\" not found", argumentList[1].text);
                            }
                        } else {
                            scriptError("Improper GOTO, expected GOTO label");
                        }
                        break;
                    case FUNCTION_GPI:
                        if (argumentList[0].type == ARGTYPE_VARIABLE && argumentList[3].exist) {
                            arithAccumulator = gpiFunction((unsigned char)argumentList[3].value);
                            accumulatorInUse = true;
                        } else {
                            scriptError("Improper GPI, expected variable = GPI(port)");
                        }
                        break;
                    case FUNCTION_GPO:
                        if (argumentList[1].exist && argumentList[2].exist) {
                            gpoFunction((unsigned char)argumentList[1].value, (unsigned char)argumentList[2].value);
                        } else {
                            scriptError("Improper GPO, expected GPO(port, value)");
                        }
                        break;
                    case FUNCTION_WAIT:
                        if (argumentList[1].exist && (argumentList[1].type == ARGTYPE_VARIABLE || argumentList[1].type == ARGTYPE_NUMERIC)) {
                            waitFunction(argumentList[1].value);
                        } else {
                            scriptError("Improper WAIT, expected WAIT(milliseconds)");
                        }
                        break;
                    case FUNCTION_BOOT:
                        if (argumentList[1].exist && (argumentList[1].type == ARGTYPE_VARIABLE || argumentList[1].type == ARGTYPE_NUMERIC)) {
                            bootFunction((FlashBank)argumentList[1].value);
                        } else {
                            scriptError("Improper BOOT, expected BOOT(bank)");
                        }
                        break;
                    case FUNCTION_FAN:
                        if (argumentList[1].exist && (argumentList[1].type == ARGTYPE_VARIABLE || argumentList[1].type == ARGTYPE_NUMERIC)) {
                            fanFunction((unsigned char)argumentList[1].value);
                        } else {
                            scriptError("Improper FAN, expected FAN(speed)");
                        }
                        break;
                    case FUNCTION_LED:
                        if (argumentList[1].exist && argumentList[1].text != NULL) {
                            ledFunction(argumentList[1].text);
                        } else {
                            scriptError("Improper LED, expected LED(\"pattern\")");
                        }
                        break;
                    case FUNCTION_LCDW:
                        if (argumentList[1].exist && argumentList[2].exist && argumentList[2].text != NULL && argumentList[2].type == ARGTYPE_STRING) {
                            if (argumentList[3].exist && (argumentList[3].type == ARGTYPE_VARIABLE || argumentList[3].type == ARGTYPE_NUMERIC))
                                lcdPrintFunction((unsigned char)argumentList[1].value, argumentList[2].text, argumentList[3].value);
                            else
                                lcdPrintFunction((unsigned char)argumentList[1].value, argumentList[2].text, xLCD.LineSize);
                        } else {
                            scriptError("Improper LCDW, expected LCDW(line, \"text\") or LCDW(line, \"text\", length)");
                        }
                        break;
                    case FUNCTION_LCDC:
                        if (argumentList[1].exist && (argumentList[1].type == ARGTYPE_VARIABLE || argumentList[1].type == ARGTYPE_NUMERIC)) {
                            lcdClearLineFunction((unsigned char)argumentList[1].value);
                        } else {
                            scriptError("Improper LCDC, expected LCDC(line)");
                        }
                        break;
                    case FUNCTION_LCDR:
                        lcdResetFunction();
                        break;
                    case FUNCTION_LCDB:
                        if (argumentList[1].exist && (argumentList[1].type == ARGTYPE_VARIABLE || argumentList[1].type == ARGTYPE_NUMERIC)) {
                            lcdBacklightFunction((unsigned char)argumentList[1].value);
                        } else {
                            scriptError("Improper LCDB, expected LCDB(value)");
                        }
                        break;
                    case FUNCTION_LCDP:
                        if (argumentList[1].exist && (argumentList[1].type == ARGTYPE_VARIABLE || argumentList[1].type == ARGTYPE_NUMERIC)) {
                            lcdPowerFunction((unsigned char)argumentList[1].value);
                        } else {
                            scriptError("Improper LCDP, expected LCDP(value)");
                        }
                        break;
                    case FUNCTION_VAR:
                        if (i == 0 && argumentList[1].exist && argumentList[1].text != NULL) {
                            if (argumentList[3].exist) {
                                variableFunction(argumentList[1].text, argumentList[3].value, &variableList, false);
                            } else {
                                variableFunction(argumentList[1].text, 0, &variableList, false);
                            }
                        } else {
                            scriptError("Improper VAR, expected VAR name or VAR name = value");
                            if (CHECK_ONLY) {
                                break;
                            }
                            goto endExecution;
                        }
                        if (CHECK_ONLY && argumentList[2].exist &&
                            (argumentList[2].type != ARGTYPE_OPERATOR || argumentList[2].value != OPTYPE_EQ || !argumentList[3].exist || argumentList[3].type == ARGTYPE_OPERATOR || argumentList[4].exist)) {
                            scriptError("Improper VAR, expected VAR name or VAR name = value");
                        }
                        break;
                    case FUNCTION_SPIR:
                        if (argumentList[0].type == ARGTYPE_VARIABLE && argumentList[1].exist) {
                            arithAccumulator = SPIRead();
                            accumulatorInUse = true;
                        } else {
                            scriptError("Improper SPIR, expected variable = SPIR()");
                        }
                        break;
                    case FUNCTION_SPIW:
                        if (argumentList[1].exist && (argumentList[1].type == ARGTYPE_VARIABLE || argumentList[1].type == ARGTYPE_NUMERIC)) {
                            SPIWrite((unsigned char)argumentList[1].value);
                        } else {
                            scriptError("Improper SPIW, expected SPIW(value)");
                        }
                        break;
                    case FUNCTION_XPAD:
                        if (argumentList[0].type == ARGTYPE_VARIABLE && argumentList[1].exist) {
                            accumulatorInUse = true;

                            if (argumentList[3].exist == false) {
                                unsigned char cycleButtons;
                                for (cycleButtons = TRIGGER_XPAD_KEY_A + 1; cycleButtons <= TRIGGER_XPAD_KEY_WHITE + 1; cycleButtons++) {
                                    arithAccumulator = XPADRead(cycleButtons);
                                    if (arithAccumulator != 0) {
                                        break;
                                    }
                                }
                            } else if (argumentList[3].type == ARGTYPE_VARIABLE && argumentList[3].value >= TRIGGER_XPAD_KEY_A + 1 && argumentList[3].value <= TRIGGER_XPAD_KEY_WHITE + 1) {
                                arithAccumulator = XPADRead(argumentList[3].value);
                            } else {
                                arithAccumulator = 0;
                                if (argumentList[3].type != ARGTYPE_VARIABLE) {
                                    scriptError("Improper XPAD, expected a button such as xpadA");
                                }
                            }
                        } else {
                            scriptError("Improper XPAD, expected variable = XPAD() or variable = XPAD(button)");
                        }
                        break;
                    case FUNCTION_END:
                        if (CHECK_ONLY) {
                            break;
                        }
                        goto endExecution;
                        break;
                    default:
                        goto endExecution;
                        break;
                    }

                } else { // Is not a function call
                    if (i == 0 && argumentList[i].type == ARGTYPE_VARIABLE) {
                        // Assignation to variable
                        if (accumulatorInUse && argumentList[1].type == ARGTYPE_OPERATOR && argumentList[1].value == OPTYPE_EQ) { // There's something to put in it.
                            argumentList[0].value = arithAccumulator;
                            // Update variable content here.
                            if (!updateVariable(argumentList[0].text, argumentList[0].value, &variableList)) {
                                goto endExecution;
                            }
                        }
                    } else if (argumentList[i].type == ARGTYPE_VARIABLE || argumentList[i].type == ARGTYPE_NUMERIC) { // From right to left, the accumulator has what is on the right
                        if (accumulatorInUse) {
                            switch (arithOpInLine) {
                            case OPTYPE_PLUS:
                                arithAccumulator += argumentList[i].value;
                                break;
                            case OPTYPE_MINUS:
                                arithAccumulator = argumentList[i].value - arithAccumulator;
                                break;
                            case OPTYPE_MULT:
                                arithAccumulator *= argumentList[i].value;
                                break;
                            case OPTYPE_DIVIDE:
                                if (arithAccumulator == 0) { // The CPU exception would hang the console
                                    if (CHECK_ONLY) {
                                        break;
                                    }
                                    goto endExecution;
                                }
                                arithAccumulator = argumentList[i].value / arithAccumulator;
                                break;
                            case OPTYPE_MOD:
                                if (arithAccumulator == 0) {
                                    if (CHECK_ONLY) {
                                        break;
                                    }
                                    goto endExecution;
                                }
                                arithAccumulator = argumentList[i].value % arithAccumulator;
                                break;
                            case OPTYPE_SHIFTUP:
                                arithAccumulator = argumentList[i].value << arithAccumulator;
                                break;
                            case OPTYPE_SHIFTDOWN:
                                arithAccumulator = argumentList[i].value >> arithAccumulator;
                                break;
                            default: // Accumulator was already used but no arithmetic operator was specified
                                break;
                            }
                        } else {
                            arithAccumulator = argumentList[i].value;
                            accumulatorInUse = true;
                        }
                    } else if (argumentList[i].type == ARGTYPE_OPERATOR) {
                        arithOpInLine = argumentList[i].value;
                    }
                }
            }
        }
    } // while(stringStopPtr < fileSize)


endExecution:
    // printk("\n     endExecution reached");
    // Text of the last line that was executed
    for (i = 0; i < 5; i++) {
        if (argumentList[i].type == ARGTYPE_STRING) {
            free(argumentList[i].text);
        }
    }

    // Flush Variable list
    for (i = 0; i < variableList.count; i++) {
        if (variableList.first == NULL)
            break;
        currentEntry       = variableList.first;
        variableList.first = currentEntry->next;
        free(currentEntry->name);
        free(currentEntry);
    }

    // Flush Label list
    for (i = 0; i < labelList.count; i++) {
        if (labelList.first == NULL)
            break;
        labelEntry      = labelList.first;
        labelList.first = labelEntry->next;
        free(labelEntry->name);
        free(labelEntry);
    }

    // Flush ifStatement list
    for (i = 0; i < ifStatementList.count; i++) {
        if (ifStatementList.first == NULL)
            break;
        ifEntry               = ifStatementList.first;
        ifStatementList.first = ifEntry->next;
        free(ifEntry);
    }

    return;
}

static bool ifFunction(int param1, unsigned char op, int param2) {
    // printk("\n     if function called : %u %u %u",param1, op, param2);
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


bool variableFunction(char *name, int initValue, _variableList *variableList, bool readOnly) {
    variableEntry *newEntry;
    int            i;
    char          *tempName = (char *)name;

    // printk("\n     variable function called : %s = %u",name, initValue);

    if (variableList->first == NULL) { // No entry in list yet
        newEntry            = (variableEntry *)malloc(sizeof(variableEntry));
        variableList->first = newEntry;
        newEntry->previous  = NULL;
    } else {
        // Check that requested variable declaration's name is not already used.
        newEntry = variableList->first;
        for (i = 0; i < variableList->count; i++) {
            if (!strcmp(newEntry->name, tempName)) {
                return false;
            }
            if (newEntry->next != NULL)
                newEntry = newEntry->next;
        }
        newEntry                 = (variableEntry *)malloc(sizeof(variableEntry));
        variableList->last->next = newEntry;           // Last entry already in list gets to point to this new entry.
        newEntry->previous       = variableList->last; // New entry is now the last one.
    }
    newEntry->next  = NULL;
    newEntry->value = initValue;
    newEntry->name  = (char *)malloc(strlen(tempName) + 1);
    if (newEntry->name == NULL)
        return false;
    sprintf(newEntry->name, "%s", tempName);
    newEntry->readOnly = readOnly;

    variableList->last = newEntry;
    variableList->count += 1;

    return true;
}

void parseFileForLabels(unsigned char *file, unsigned int fileSize, _labelList *labelList) {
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
            strncpy(compareBuf, (char *)&file[stringStartPtr], lineLength);
            // Manually append terminating character at the end of the string
            compareBuf[lineLength] = '\0';
            // if(compareBuf[0] != '\0')
            // printk("\n       %s", compareBuf); //debug, print the whole file line by line.

            if (compareBuf[0] == '$') { // Label detected.
                addNewLabel(labelList, compareBuf, stringStartPtr);
            }
        }
        stringStartPtr = ++stringStopPtr; // Prepare to move on to next line.
    }
}

bool parseFileForIFStatements(unsigned char *file, unsigned int fileSize, _ifStatementList *ifStatementList) {
    int               stringStartPtr = 0, stringStopPtr = 0, stringTempPtr;
    char              compareBuf[7]; // 6 characters + terminator
    ifStatementEntry *newEntry;
    while (stringStopPtr < fileSize) {                                    // We stay in file
        while (stringStopPtr < fileSize && file[stringStopPtr] != '\n') { // While we don't hit a new line and still in file
            stringStopPtr++;                                              // Move on to next character in file.
        }
        checkedLine(stringStartPtr);
        stringTempPtr = stringStartPtr;
        while (file[stringTempPtr] != '(' && file[stringTempPtr] != '\n' && file[stringTempPtr] != '\0' && stringTempPtr < (stringStartPtr + 6))
            stringTempPtr += 1;
        if ((stringTempPtr - stringStartPtr) >= 2) { // Detected something on this line.
            // stringStartPtr is now a beginning of the line and stringStopPtr is at the end of it.
            // Copy necessary text in compareBuf.
            strncpy(compareBuf, (char *)&file[stringStartPtr], stringTempPtr - stringStartPtr);
            // Manually append terminating character at the end of the string
            compareBuf[stringTempPtr - stringStartPtr] = '\0';
            stringStartPtr                             = ++stringStopPtr; // Prepare to move on to next line.

            // Search for either IF ELSE or ENDIF strings.
            if (!strcmp(compareBuf, "IF")) {
                newEntry                 = (ifStatementEntry *)malloc(sizeof(ifStatementEntry));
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
        } else
            stringStartPtr = ++stringStopPtr; // Prepare to move on to next line.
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

void addNewLabel(struct _labelList *labelList, char *compareBuf, int position) {
    int         tempPtr = 1; // Start checking after '$' character
    labelEntry *newLabelEntry;
    while (compareBuf[tempPtr] != '\0' && tempPtr < 100) {
        tempPtr += 1;
    }
    if (tempPtr >= 2) { // There was at least one character after the '$' so we have a label.
        newLabelEntry = (labelEntry *)malloc(sizeof(labelEntry));
        if (labelList->count == 0) { // First entry in list
            labelList->first        = newLabelEntry;
            newLabelEntry->previous = NULL;
        } else {
            labelList->last->next   = newLabelEntry;   // Last entry already in list gets to point to this new entry.
            newLabelEntry->previous = labelList->last; // New entry is now the last one.
        }
        newLabelEntry->next      = NULL;
        newLabelEntry->stringPos = position;                // Place position of next line.
        newLabelEntry->name      = (char *)malloc(tempPtr); // is +1 because of terminating character.
        strncpy(newLabelEntry->name, &compareBuf[1], tempPtr - 1);
        newLabelEntry->name[tempPtr - 1] = '\0';

        labelList->last                  = newLabelEntry;
        labelList->count += 1;

        if (CHECK_ONLY) {
            for (labelEntry *other = labelList->first; other != newLabelEntry; other = other->next) {
                if (!strcmp(other->name, newLabelEntry->name)) {
                    scriptError("Label \"%s\" already exists, GOTO goes to the first one", other->name);
                }
            }
        }
    } else {
        scriptError("Label without a name");
    }
}

bool checkEndOfArgument(char *compareBuf, int position) {

    // For string declaration, which must be in " "
    if (position >= 1) {
        if (compareBuf[position - 1] == '\"' && !stringDeclaration) {
            stringDeclaration = true;
            return true;
        }

        if ((compareBuf[position - 1] == '\"' || compareBuf[position] == '\0') && stringDeclaration) {
            stringDeclaration = false;
            return false;
        }

        // Still in text string
        if (stringDeclaration)
            return true;
    }
    stringDeclaration = false;

    // Start by easy cases where it's clear we're at the end of an argument
    if (compareBuf[position] == '\0')
        return false;
    if (compareBuf[position] == '(')
        return false;
    if (compareBuf[position] == '#')
        return false;
    if (compareBuf[position] == ')')
        return false;
    if (compareBuf[position] == ',')
        return false;

    // Single character operators.
    if (compareBuf[position] == '+' || compareBuf[position] == '-' || compareBuf[position] == '*' || compareBuf[position] == '/' || compareBuf[position] == '%')
        return false;

    // Cases where there is not space between operator and preceding argument
    if (position >= 1) {
        if (compareBuf[position] == '!')
            return false;
        if (compareBuf[position] == '>' && compareBuf[position - 1] != '>')
            return false;
        if (compareBuf[position] == '<' && compareBuf[position - 1] != '<')
            return false;
        if (compareBuf[position] == '=' && compareBuf[position - 1] != '=' && compareBuf[position - 1] != '!' && compareBuf[position - 1] != '>' && compareBuf[position - 1] != '<')
            return false;
    }


    if (position >= 2) {
        if ((compareBuf[position - 2] == '>' && compareBuf[position - 1] == '>') || (compareBuf[position - 2] == '<' && compareBuf[position - 1] == '<'))
            return false;
    }

    // Minus sign of a number, when there is nothing to subtract from
    if (position >= 2 && compareBuf[position - 1] == '-' && compareBuf[position] >= '0' && compareBuf[position] <= '9' &&
        strchr("=<>+-*/%(,", compareBuf[position - 2]) != NULL)
        return true;

    // Cases where there is not space between operator and following argument
    if (position >= 1) {
        if (compareBuf[position - 1] == '+' || compareBuf[position - 1] == '-' || compareBuf[position - 1] == '*' || compareBuf[position - 1] == '/' || compareBuf[position - 1] == '%')
            return false;

        if (compareBuf[position - 1] == '=' && compareBuf[position] != '=')
            return false;

        if (compareBuf[position - 1] == '>' && compareBuf[position] != '=' && compareBuf[position] != '>')
            return false;

        if (compareBuf[position - 1] == '<' && compareBuf[position] != '=' && compareBuf[position] != '<')
            return false;
    }

    if (position == 3)
        if (compareBuf[position - 3] == 'V' && compareBuf[position - 2] == 'A' && compareBuf[position - 1] == 'R')
            return false;
    if (position == 4)
        if (compareBuf[position - 4] == 'G' && compareBuf[position - 3] == 'O' && compareBuf[position - 2] == 'T' && compareBuf[position - 1] == 'O')
            return false;

    return true;
}

// Function return indicates what type of argument this is.
//-1 is unknown/skip
// 0 is for function call
// 1 is for operator
// 2 is for variable call
// 3 is for numerical value
// 4 for string or
int decodeArgument(char *inputArg, int *outNum, char **string, _variableList *variableList) {
    int            i;
    bool           operatorDetected = false;
    variableEntry *tempVariableEntry;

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

    if (operatorDetected)
        return ARGTYPE_OPERATOR;


    if (inputArg[0] != '\"') {
        tempVariableEntry = variableList->first;
        for (i = 0; i < variableList->count; i++) {
            if (!strcmp(tempVariableEntry->name, inputArg)) {
                *outNum = tempVariableEntry->value;
                *string = tempVariableEntry->name;
                return ARGTYPE_VARIABLE;
            }
            if (tempVariableEntry->next != NULL)
                tempVariableEntry = tempVariableEntry->next;
            else
                break;
        }
        /*
                //Negative number?
                if(inputArg[0] == '-')
                    i = 1;
                else
                    i = 0;

                if(inputArg[i] >= '0' && inputArg[i] <= '9'){
                    *outNum = atoi(&inputArg[i]);
                    return ARGTYPE_NUMERIC;
                }
        */
        // Is it a number?
        if ((inputArg[0] >= '0' && inputArg[0] <= '9') || (inputArg[0] == '0' && inputArg[1] == 'x') || (inputArg[0] == '-')) {
            *outNum = strtol(inputArg, NULL, 0);
            return ARGTYPE_NUMERIC;
        }
        i = 0;
    } else {   // Arg starts with "\""
        i = 2; // Skip both leading and ending "\""
    }

    // Must be string.
    i       = strlen(inputArg) - i;
    *string = (char *)malloc(i + 1);
    strncpy(*string, inputArg[0] == '\"' ? &inputArg[1] : inputArg, i);
    *(*string + i) = '\0';

    return ARGTYPE_STRING;
}

bool updateVariable(char *name, int value, _variableList *variableList) {
    variableEntry *currentEntry = variableList->first;
    int            i;

    for (i = 0; i < variableList->count; i++) {
        if (!strcmp(currentEntry->name, name)) {
            if (!(currentEntry->readOnly))
                currentEntry->value = value;
            break;
        }
        if (currentEntry->next != NULL)
            currentEntry = currentEntry->next;
        else {
            return false;
        }
    }
    return true;
}

// Remove comments and spaces. file is replaced by a new buffer. Returns its size, or 0 if there is nothing to run.
int trimScript(unsigned char **file, unsigned int fileSize) {
    int  newSize = 0, stringStartPtr = 0, stringStopPtr = 0;
    bool CRdetected;
    bool insideTextString;

    int  linePtr, tempPtr;

    // Linked list of individual lines of text without space,
    // terminating with either new line character or terminating character for last line.
    typedef struct segment {
        char            lineBuf[MAXINSTRUCTIONLENGTH + 1];
        struct segment *nextSegment;
    } segment;

    segment *firstSegment   = NULL;
    segment *currentSegment = NULL;


    while (stringStopPtr < fileSize) {                                       // We stay in file
        while (stringStopPtr < fileSize && (*file)[stringStopPtr] != '\n') { // While we don't hit a new line and still in file
            stringStopPtr++;                                                 // Move on to next character in file.
        }
        while (stringStartPtr < stringStopPtr && ((*file)[stringStartPtr] == ' ' || (*file)[stringStartPtr] == '\t')) // Skip leading spaces for indentation;
            stringStartPtr++;
        if (stringStartPtr == stringStopPtr || (*file)[stringStartPtr] == '#') { // This is a comment or empty line

            stringStartPtr = ++stringStopPtr; // Prepare to move on to next line.
            continue;
        }

        CRdetected          = (*file)[stringStopPtr - 1] == '\r' ? 1 : 0; // Dos formatted line?
        linePtr             = stringStartPtr;

        // We now have a complete line, that is not a comment, without leading space or tab and Carriage return character marked if present.
        // We need to remove all space characters

        segment *newSegment = (segment *)malloc(sizeof(segment));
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
            if ((*file)[linePtr] == '\"')
                insideTextString = !insideTextString;
            if (((*file)[linePtr] != ' ' && (*file)[linePtr] != '\t') || insideTextString) {
                if ((*file)[linePtr] == '\t' && insideTextString)
                    currentSegment->lineBuf[tempPtr] = ' ';
                else
                    // Copy into list element character by character as long as it's not a space.
                    currentSegment->lineBuf[tempPtr] = (*file)[linePtr];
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
    while (currentSegment->lineBuf[tempPtr] != '\n')
        tempPtr += 1;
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
    *file = (unsigned char *)malloc(newSize);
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
