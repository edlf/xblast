// SPDX-License-Identifier: GPL-2.0-or-later

#define _FILE_OFFSET_BITS 64
#include "pc.h"
#include "pc_tools/tests/host.h"
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#define SAVED_FOLDER SOURCE_FOLDER "/output/simulator/"

extern volatile uint32_t msCount; // Of the firmware

Shared*                  shared;

static int               drive;

// They would be shown each time it's closed. The tests look for them.
const char*              __asan_default_options(void) {
    return "detect_leaks=0";
}

static void fail(const char* what) {
    perror(what);
    exit(1);
}

void pcMapMemory(uint32_t address, uint32_t size) {
    void* const wanted = (void*)address;

    if (mmap(wanted, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE | MAP_NORESERVE, -1, 0) != wanted) {
        fail("Unable to use the addresses of the Xbox");
    }
}

uint64_t pcGetTime(void) {
    struct timespec now;

    clock_gettime(CLOCK_MONOTONIC, &now);
    return now.tv_sec * 1000000ULL + now.tv_nsec / 1000;
}

void pcSleep(void) {
    usleep(1000);
}

static FILE* openSaved(const char* name, const char* mode) {
    char path[1000];

    strcpy(path, SAVED_FOLDER);
    strncat(path, name, 100);
    return fopen(path, mode);
}

bool pcOpenDrive(uint64_t size) {
    drive = open(SAVED_FOLDER "drive.img", O_RDWR | O_CREAT | (shared->isNew ? O_TRUNC : 0), 0644);
    if (drive < 0) {
        fail("Unable to open " SAVED_FOLDER "drive.img");
    }
    if (lseek(drive, 0, SEEK_END) == size) {
        return false;
    }
    if (ftruncate(drive, size) != 0) { // Only uses the space of what gets written
        fail("Unable to create " SAVED_FOLDER "drive.img");
    }
    return true;
}

bool hostReadDisk(uint64_t offset, void* buffer, uint32_t size) {
    return pread(drive, buffer, size, offset) == size;
}

bool hostWriteDisk(uint64_t offset, const void* buffer, uint32_t size) {
    return pwrite(drive, buffer, size, offset) == size;
}

bool pcLoad(const char* name, void* data, uint32_t size) {
    FILE* const file     = shared->isNew ? NULL : openSaved(name, "rb");
    bool        isLoaded = false;

    if (file != NULL) {
        isLoaded = fread(data, 1, size, file) == size;
        fclose(file);
    }
    return isLoaded;
}

void pcSave(const char* name, const void* data, uint32_t size) {
    FILE* const file = openSaved(name, "wb");

    if (file == NULL || fwrite(data, 1, size, file) != size) {
        perror(name);
    }
    if (file != NULL) {
        fclose(file);
    }
}

uint32_t pcReadSource(const char* name, void* data, uint32_t maxSize) {
    char     path[1000];
    FILE*    file;
    uint32_t size = 0;

    strcpy(path, SOURCE_FOLDER "/");
    strncat(path, name, 100);
    file = fopen(path, "rb");
    if (file != NULL) {
        size = fread(data, 1, maxSize, file);
        fclose(file);
    }
    return size;
}

void pcExit(int code) {
    exit(code);
}

void hostPrint(const char* text) {
    fputs(text, stdout);
    fflush(stdout);
}

void hostMissing(const char* function) {
    printf("%s() isn't available in the simulator. Add it to pc_tools/simulator/hardware.c.\n", function);
    exit(1);
}

// Like the timer interrupt of the Xbox
static void updateTime(int signal) {
    msCount = pcGetTime() / 1000;
}

// window.c starts it, with the number of the file that has the shared memory
int main(int argc, char** argv) {
    const struct itimerval every1ms = {.it_interval.tv_usec = 1000, .it_value.tv_usec = 1000};
    const struct sigaction action   = {.sa_handler = updateTime, .sa_flags = SA_RESTART};

    if (argc != 2) {
        printf("Use bin/simulator instead.\n");
        return 1;
    }
    prctl(PR_SET_PDEATHSIG, SIGKILL); // Never stays without its window
    signal(SIGINT, SIG_IGN);          // Ctrl+C closes the window, that saves the settings
    shared = mmap(NULL, sizeof(Shared), PROT_READ | PROT_WRITE, MAP_SHARED, atoi(argv[1]), 0);
    if (shared == MAP_FAILED) {
        fail("Unable to use the shared memory");
    }
    sigaction(SIGALRM, &action, NULL);
    setitimer(ITIMER_REAL, &every1ms, NULL);
    runXBlastOS();
    return 1; // Never happens
}
