// SPDX-License-Identifier: GPL-2.0-or-later

#define _FILE_OFFSET_BITS 64
#include "host.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static FILE* disk;

void         hostPrint(const char* text) {
    fputs(text, stdout);
    fflush(stdout);
}

void hostMissing(const char* function) {
    printf("%s() isn't available in the tests. Add it to fakes.c, or its file to FIRMWARE in the Makefile.\n", function);
    fflush(stdout);
    exit(1);
}

void hostNewDisk(void) {
    if (disk != NULL) {
        fclose(disk);
    }
    disk = tmpfile();
    if (disk == NULL) {
        perror("Unable to create the test drive");
        exit(2);
    }
}

bool hostReadDisk(uint64_t offset, void* buffer, uint32_t size) {
    memset(buffer, 0, size); // What was never written
    return pread(fileno(disk), buffer, size, offset) >= 0;
}

bool hostWriteDisk(uint64_t offset, const void* buffer, uint32_t size) {
    return pwrite(fileno(disk), buffer, size, offset) == size;
}

uint32_t hostReadFile(const char* path, void* buffer, uint32_t size) {
    FILE*    file   = fopen(path, "rb");
    uint32_t length = 0;

    if (file != NULL) {
        length = fread(buffer, 1, size, file);
        fclose(file);
    }
    if (length == 0 || length == size) {
        printf("Unable to read %s, or it's too big.\n", path);
        fflush(stdout);
        exit(1);
    }
    return length;
}
