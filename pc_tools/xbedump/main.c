// SPDX-License-Identifier: GPL-2.0-or-later

// Shows what's in an XBE file, checks it and signs it. Only works on little-endian computers.

#include "xbedump.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define OUTPUT_FILE "out.xbe"

static void showUsage(void) {
    printf("Usage: xbe [xbefile] [options]\n\n"

           "  -da          Dumps the complete XBE Header Structure\n"
           "  -dh          Dumps the Header info\n"
           "  -dc          Dumps the Certificate\n"
           "  -ds          Dumps the Sections\n"
           "  -dl          Dumps the Library Sections\n\n"

           "  -vh          Verifies the .xbe Header \n"
           "  -wb          Writes back the update to file " OUTPUT_FILE " \n\n"

           "  -sm          Uses Microsoft Signature (default mode)\n"
           "               (Note: Signing not possible, as we do not have the private key)\n"
           "  -shabibi     Uses the Habibi Signature Keys\n"
           "  -st          Uses the Test Keys i have created .. leaves the XOR unchanged\n\n"

           "  -d1          Debug output for option -vh\n\n"

           "  ---- Special Options -----\n\n"

           "  -habibi      Special Option, Signs the xbe with Habibi Key and Sets all media flags\n"
           "  -sign        Special Option, Signs the xbe with the test key\n"
           "               patches the XOR Keys\n"
           "  -xbgs        Dumps xbgs output\n"
           "  ?            Display Help\n\n"

           "(C)2002,2003 by XBL Team (hamtitampti) \n");
}

static void signWith(Options* options, KeyType key) {
    memset(options, 0, sizeof(*options)); // The ones before it don't count
    options->check = true;
    options->write = true;
    options->sign  = true;
    options->key   = key;
}

// Others are ignored, like -sm: it's what is used without the other keys
static void addOption(Options* options, const char* text) {
    if (strcmp(text, "-da") == 0) {
        options->showHeader      = true;
        options->showCertificate = true;
        options->showSections    = true;
        options->showLibraries   = true;
    } else if (strcmp(text, "-dh") == 0) {
        options->showHeader = true;
    } else if (strcmp(text, "-dc") == 0) {
        options->showCertificate = true;
    } else if (strcmp(text, "-ds") == 0) {
        options->showSections = true;
    } else if (strcmp(text, "-dl") == 0) {
        options->showLibraries = true;
    } else if (strcmp(text, "-xbgs") == 0) {
        options->showXbgs = true;
    } else if (strcmp(text, "-vh") == 0) {
        options->check = true;
    } else if (strcmp(text, "-d1") == 0) {
        options->check       = true;
        options->showDetails = true;
    } else if (strcmp(text, "-wb") == 0) {
        options->check = true;
        options->write = true;
    } else if (strcmp(text, "-st") == 0) {
        options->key = Key_Test;
    } else if (strcmp(text, "-shabibi") == 0) {
        options->key = Key_Habibi;
    } else if (strcmp(text, "-sign") == 0) {
        signWith(options, Key_Test);
    } else if (strcmp(text, "-habibi") == 0) {
        signWith(options, Key_Habibi);
    }
}

// Ends the program if it fails. The result has to be freed.
static XBE_HEADER* loadFile(const char* name, size_t* size) {
    FILE* file = fopen(name, "rb");
    void* data;

    if (file == NULL) {
        fprintf(stderr, "Error opening %s - %s\n", name, strerror(errno));
        exit(1);
    }
    fseek(file, 0, SEEK_END);
    *size = ftell(file);
    fseek(file, 0, SEEK_SET);

    data = malloc(*size);
    if (*size < sizeof(XBE_HEADER) || data == NULL || fread(data, 1, *size, file) != *size) {
        fprintf(stderr, "Error reading %s\n", name);
        exit(1);
    }
    fclose(file);
    return data;
}

static void writeFile(const char* name, const void* data, size_t size) {
    FILE* file = fopen(name, "wb");

    if (file == NULL || fwrite(data, 1, size, file) != size || fclose(file) != 0) {
        fprintf(stderr, "\nError writing %s - %s\n", name, strerror(errno));
        exit(1);
    }
}

int main(int argc, const char* argv[]) {
    Options     options = {0};
    XBE_HEADER* header;
    size_t      size;

    if (argc == 2 && strcmp(argv[1], "--test") == 0) { // If it can be started
        return 0;
    }
    if (argc <= 2) {
        showUsage();
        return 0;
    }
    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "?") == 0) {
            showUsage();
            return 0;
        }
        addOption(&options, argv[i]);
    }

    if (options.showXbgs == false) {
        printf("XBE Dumper 0.5-BETA Release\n");
    }
    selectKey(options.key);

    header = loadFile(argv[1], &size);
    if (options.showXbgs) {
        showXbgs(header);
    } else {
        showXBE(header, &options);
    }
    if (options.check) {
        checkXBE(header, &options);
    }
    if (options.write) {
        writeFile(OUTPUT_FILE, header, size);
    }
    free(header);

    if (options.sign) {
        const Options checkOnly = {.check = true};

        printf("\n File " OUTPUT_FILE " created, verifying it ...\n\n");
        header = loadFile(OUTPUT_FILE, &size);
        checkXBE(header, &checkOnly);
        free(header);
    }
    return 0;
}
