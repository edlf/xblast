/*
 * scriptChecker.c
 *
 *  Created on: Jan 16, 2015
 *      Author: bennydiamond
 */

#include "../../xblast/scriptEngine/xblastScriptEngine.h"
#include "wrapper.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    int  number; // In the original file
    char error[200];
} ScriptLine;

static ScriptLine    *lines;
static int            lineCount;
static int            currentLine;
static unsigned char *script; // Without comments, spaces and empty lines

static void          *allocate(size_t size) {
    void *memory = malloc(size);

    if (memory == NULL) {
        printf("Not enough memory.\n");
        exit(2);
    }
    return memory;
}

static unsigned char *readFile(const char *filename, unsigned int *size) {
    FILE          *file = fopen(filename, "rb");
    unsigned char *content;
    long           length;

    if (file == NULL) {
        perror(filename);
        exit(2);
    }
    fseek(file, 0, SEEK_END);
    length = ftell(file);
    if (length < 0 || length > 1024 * 1024) {
        printf("%s: not a script.\n", filename);
        exit(2);
    }
    fseek(file, 0, SEEK_SET);
    content = allocate(length + 1);
    *size   = fread(content, 1, length, file);
    fclose(file);
    return content;
}

// Finds which lines of the file are in the trimmed script
static void findLines(const unsigned char *content, unsigned int size) {
    int number = 1;

    lines      = allocate((size + 1) * sizeof(ScriptLine));
    for (unsigned int start = 0, end; start < size; start = end + 1, number++) {
        unsigned char *line;

        for (end = start; end < size && content[end] != '\n'; end++)
            ;
        line = allocate(end - start + 1);
        memcpy(line, &content[start], end - start);
        if (trimScript(&line, end - start) != 0) {
            lines[lineCount].number   = number;
            lines[lineCount].error[0] = '\0';
            lineCount++;
        }
        free(line);
    }
}

void checkedLine(int position) {
    currentLine = 0;
    for (int i = 0; i < position; i++) {
        currentLine += script[i] == '\n';
    }
}

// Only the first error of a line is kept, the next ones are often caused by it.
void scriptError(const char *format, ...) {
    ScriptLine *line = &lines[currentLine];
    va_list     args;

    if (line->error[0] == '\0') {
        va_start(args, format);
        vsnprintf(line->error, sizeof(line->error), format, args);
        va_end(args);
    }
}

int main(int argc, const char *argv[]) {
    unsigned int size;
    int          errorCount = 0;

    if (argc != 2) {
        printf("XBlast OS script checker.\nUsage: %s file.script\n", argv[0]);
        return 2;
    }

    script = readFile(argv[1], &size);
    findLines(script, size);
    size = trimScript(&script, size);
    if (size == 0) {
        printf("%s: nothing to run in this file.\n", argv[1]);
        errorCount++;
    } else {
        runScript(script, size, 0, NULL);
        for (int i = 0; i < lineCount; i++) {
            if (lines[i].error[0] != '\0') {
                printf("%s:%d: %s\n", argv[1], lines[i].number, lines[i].error);
                errorCount++;
            }
        }
        if (errorCount == 0) {
            printf("%s: no errors found.\n", argv[1]);
        }
    }

    free(script);
    free(lines);
    return errorCount == 0 ? 0 : 1;
}
