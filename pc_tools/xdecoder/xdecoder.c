// SPDX-License-Identifier: GPL-2.0-or-later

// Lists the X-codes of a BIOS image in a text file. They're written with the macros of boot_rom/2bBootStartup.S, so that
// they can be copied there.

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define BIOS_SIZE     (256 * 1024)
#define XCODES_OFFSET 0x80
#define XCODES_SIZE   0x3000
#define XCODE_SIZE    9 // The command and two values of 4 bytes
#define XCODE_COUNT   (XCODES_SIZE / XCODE_SIZE)
#define MAX_EMPTY     6 // After that many, the rest isn't X-codes anymore

#define SMBUS             0xC000
#define SMBUS_WRITE_COUNT 6 // X-codes of SMB_xcode_Write

#define COMMAND_EMPTY    0x00
#define COMMAND_RESULT   0x07 // Does the command in the first value, with the last result
#define COMMAND_IF_GOTO  0x08
#define COMMAND_GOTO     0x09
#define COMMAND_OUT_BYTE 0x11
#define COMMAND_IN_BYTE  0x12

typedef struct {
    uint8_t  command;
    uint32_t first, second;
} Xcode;

typedef struct {
    uint8_t     command;
    const char* name;
    bool        hasFirst, hasSecond;
} Macro;

static uint32_t readValue(const uint8_t* data) {
    return data[0] | data[1] << 8 | data[2] << 16 | (uint32_t)data[3] << 24;
}

// Returns how many there are
static int readXcodes(const uint8_t* data, Xcode* xcodes) {
    int count = 0, emptyCount = 0;

    for (int i = 0; i < XCODE_COUNT && emptyCount < MAX_EMPTY; i++) {
        const uint8_t* xcode = &data[i * XCODE_SIZE];

        if (xcode[0] == COMMAND_EMPTY) {
            emptyCount++;
            continue;
        }
        xcodes[count].command = xcode[0];
        xcodes[count].first   = readValue(&xcode[1]);
        xcodes[count].second  = readValue(&xcode[5]);
        count++;
    }
    return count;
}

static Macro getMacro(const Xcode* xcode) {
    static const Macro macros[] = {
        {            0x02,      "xcode_peek",  true, false},
        {            0x03,      "xcode_poke",  true,  true},
        {            0x04,    "xcode_pciout",  true,  true},
        {            0x05,   "xcode_pciin_a",  true, false},
        {            0x06, "xcode_bittoggle",  true,  true},
        { COMMAND_IF_GOTO,   "xcode_ifngoto",  true,  true},
        {    COMMAND_GOTO,      "xcode_goto", false,  true},
        {COMMAND_OUT_BYTE,      "xcode_outb",  true,  true},
        { COMMAND_IN_BYTE,       "xcode_inb",  true, false},
        {            0xEE,       "xcode_END",  true, false},
    };
    static const Macro resultMacros[] = {
        {            0x03,   "xcode_poke_a", false, true},
        {            0x04, "xcode_pciout_a", false, true},
        {COMMAND_OUT_BYTE,   "xcode_outb_a", false, true},
    };
    const Macro unknown = {xcode->command, NULL, true, true};

    if (xcode->command == COMMAND_RESULT) {
        for (int i = 0; i < sizeof(resultMacros) / sizeof(resultMacros[0]); i++) {
            if (resultMacros[i].command == xcode->first) {
                return resultMacros[i];
            }
        }
        return unknown;
    }
    for (int i = 0; i < sizeof(macros) / sizeof(macros[0]); i++) {
        if (macros[i].command == xcode->command) {
            return macros[i];
        }
    }
    return unknown;
}

static void printFirst(FILE* file, const Xcode* xcode) {
    const bool     isPort = xcode->command == COMMAND_OUT_BYTE || xcode->command == COMMAND_IN_BYTE;
    const uint32_t offset = xcode->first - SMBUS;

    if (isPort && xcode->first == SMBUS) {
        fprintf(file, "SMBUS");
    } else if (isPort && xcode->first > SMBUS && offset <= 0xFF) {
        fprintf(file, "SMBUS+%u", offset);
    } else {
        fprintf(file, "0x%08x", xcode->first);
    }
}

static void printSecond(FILE* file, const Xcode* xcode) {
    uint32_t value = xcode->second;

    if (xcode->command == COMMAND_IF_GOTO || xcode->command == COMMAND_GOTO) {
        // In bytes from the next X-code. The macros want a number of X-codes from this one, it's negative to go back.
        value = (int32_t)value / XCODE_SIZE + 1;
    }
    fprintf(file, "0x%08x", value);
}

static void printXcode(FILE* file, const Xcode* xcode) {
    const Macro macro = getMacro(xcode);

    if (macro.name != NULL) {
        fprintf(file, "%s(", macro.name);
    } else {
        fprintf(file, "!!err_value=0x%02x(", macro.command);
    }
    if (macro.hasFirst) {
        printFirst(file, xcode);
    }
    if (macro.hasFirst && macro.hasSecond) {
        fprintf(file, ", ");
    }
    if (macro.hasSecond) {
        printSecond(file, xcode);
    }
    fprintf(file, ");\n");
}

static bool isSMBusWrite(const Xcode* xcodes) {
    // What SMB_xcode_Write makes. The first two have the register and the value, and xcode_inb doesn't use its second one.
    static const Xcode expected[SMBUS_WRITE_COUNT] = {
        {COMMAND_OUT_BYTE, SMBUS + 8,               0},
        {COMMAND_OUT_BYTE, SMBUS + 6,               0},
        {COMMAND_OUT_BYTE, SMBUS + 2,            0x0A},
        { COMMAND_IN_BYTE,     SMBUS,               0},
        { COMMAND_IF_GOTO,      0x10, -2 * XCODE_SIZE}, // Back to the one before this
        {COMMAND_OUT_BYTE,     SMBUS,            0x10},
    };

    for (int i = 0; i < SMBUS_WRITE_COUNT; i++) {
        if (xcodes[i].command != expected[i].command || xcodes[i].first != expected[i].first) {
            return false;
        }
        if (i >= 2 && expected[i].command != COMMAND_IN_BYTE && xcodes[i].second != expected[i].second) {
            return false;
        }
    }
    return true;
}

static void printXcodes(FILE* file, const Xcode* xcodes, int count) {
    int i = 0;

    while (i < count) {
        if (count - i >= SMBUS_WRITE_COUNT && isSMBusWrite(&xcodes[i])) {
            fprintf(file, "SMB_xcode_Write(0x%08x, 0x%08x);\n", xcodes[i].second, xcodes[i + 1].second);
            i += SMBUS_WRITE_COUNT;
        } else {
            printXcode(file, &xcodes[i]);
            i++;
        }
    }
}

static bool readBIOS(const char* name, uint8_t* bios) {
    FILE* file = fopen(name, "rb");
    bool  isRead;

    if (file == NULL) {
        printf("Unable to open \"%s\".\n", name);
        return false;
    }
    isRead = fread(bios, 1, BIOS_SIZE, file) == BIOS_SIZE && fgetc(file) == EOF;
    fclose(file);
    if (isRead == false) {
        printf("\"%s\" isn't a BIOS image of 256KB.\n", name);
    }
    return isRead;
}

// "folder/bios.bin" becomes "folder/bios_xcode.txt"
static bool getOutputName(const char* input, char* output, size_t size) {
    const char* folderEnd = strrchr(input, '/');
    const char* extension = strrchr(folderEnd != NULL ? folderEnd : input, '.');
    const int   length    = extension != NULL ? extension - input : strlen(input);

    return snprintf(output, size, "%.*s_xcode.txt", length, input) < size;
}

int main(int argc, char* argv[]) {
    static uint8_t bios[BIOS_SIZE];
    static Xcode   xcodes[XCODE_COUNT];
    char           outputName[4096];
    FILE*          output;

    if (argc != 2) {
        printf("Usage: %s bios.bin\n", argv[0]);
        return 1;
    }
    if (readBIOS(argv[1], bios) == false) {
        return 1;
    }
    output = getOutputName(argv[1], outputName, sizeof(outputName)) ? fopen(outputName, "w") : NULL;
    if (output == NULL) {
        printf("Unable to create the text file.\n");
        return 1;
    }
    printXcodes(output, xcodes, readXcodes(&bios[XCODES_OFFSET], xcodes));
    if (fclose(output) != 0) {
        printf("Unable to write \"%s\".\n", outputName);
        return 1;
    }
    printf("\"%s\" created.\n", outputName);
    return 0;
}
