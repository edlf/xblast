#ifndef TESTS_FAKEDRIVE_H_
#define TESTS_FAKEDRIVE_H_

#include <stdbool.h>
#include <stdint.h>

#define FAKE_SECTORS 64 // Sectors that a drive can remember

// A drive that understands the same commands as real ones. Set by resetDrives(), can be changed after.
typedef struct {
    bool           exists;
    bool           isAtapi;
    unsigned short identify[256];
    unsigned char  password[32];
    unsigned char  masterPassword[32];
    int            failingCommands; // The next commands that are refused
    unsigned char  refusedCommand;  // Always, if not 0
    int            failingReads;    // The next ones that don't send their data
    int            failingWrites;   // The next blocks of data that can't be written
    bool           needsAttention;  // ATAPI: fails until it gets REQUEST SENSE
    bool           isFailing;       // What SMART RETURN STATUS says

    // What it received
    unsigned char  transferMode;
    int            flushCount;
    uint64_t       lastSector; // Of the last read or write command
    unsigned int   lastCount;
    unsigned char  lastCommand;
    int            blocksWritten;

    uint64_t       sectorNumbers[FAKE_SECTORS];
    unsigned char  sectors[FAKE_SECTORS][2048];
    int            sectorCount;
} FakeDrive;

extern FakeDrive drives[2];

// A hard drive as master and a DVD drive as slave
void             resetDrives(void);
unsigned char   *getFakeSector(FakeDrive *drive, uint64_t number); // Zeros if it's a new one

unsigned char    fakeInputByte(unsigned short port);
unsigned short   fakeInputWord(unsigned short port);
void             fakeOutputByte(unsigned short port, unsigned char value);
void             fakeOutputWord(unsigned short port, unsigned short value);

#endif /* TESTS_FAKEDRIVE_H_ */
