// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef TESTS_FAKEDRIVE_H_
#define TESTS_FAKEDRIVE_H_

#include <stdbool.h>
#include <stdint.h>

#define FAKE_SECTORS 64 // Sectors that a drive can remember

// A drive that understands the same commands as real ones. Set by resetDrives(), can be changed after.
typedef struct {
    bool     exists;
    bool     isAtapi;
    uint16_t identify[256];
    uint8_t  password[32];
    uint8_t  masterPassword[32];
    int      wrongPasswords;  // It's locked out after 5
    bool     isHoldingCable;  // The slave, until its first command. The master detects 40 conductors then.
    int      failingCommands; // The next commands that are refused
    uint8_t  refusedCommand;  // Always, if not 0
    int      failingReads;    // The next ones that don't send their data
    int      failingWrites;   // The next blocks of data that can't be written
    bool     needsAttention;  // ATAPI: fails until it gets REQUEST SENSE
    bool     isAlwaysAsking;  // ATAPI: REQUEST SENSE doesn't help
    bool     isFailing;       // What SMART RETURN STATUS says
    uint8_t  hangingCommand;  // Stays busy forever after this one, if not 0
    bool     isDeadAfterReset;
    int      udmaError;    // UDMA_... of the UDMA reads and writes
    int      udmaFailures; // Only for the next ones. All of them if it's 0.

    // What it received
    uint8_t  transferMode;
    uint8_t  udmaMode;  // Same, only the UDMA ones
    int      udmaCount; // Transfers that were tried
    int      resetCount;
    int      flushCount;
    int      standbyCount;
    uint64_t lastSector; // Of the last read or write command
    uint32_t lastCount;
    uint8_t  lastCommand;
    int      blocksWritten;

    // Vendor-specific unlock: a fake service area and a fake Seagate diagnostic terminal
    uint8_t  serviceArea[8192]; // WD: the module. Seagate: the ASCII dump of the "B570"/"B0,0" command.
    uint32_t serviceAreaLen;
    bool     wdServiceMode; // After the WD module 42 service command
    bool     wdVscMode;     // After the WD ROYL enable command
    int      sgState;       // 1 once in the Seagate diagnostic terminal
    char     sgCommand[64]; // The terminal command being typed, until its Return
    uint32_t sgCommandLen;
    char     sgResponse[2048]; // What the terminal sends back
    uint32_t sgResponseLen;
    uint32_t sgResponsePos;

    bool     isOnDisk; // What it has is in the file of host.h, instead of here
    uint64_t sectorNumbers[FAKE_SECTORS];
    uint8_t  sectors[FAKE_SECTORS][2048];
    int      sectorCount;
} FakeDrive;

// udmaError
#define UDMA_BAD_SECTOR   1 // The drive stops in the middle
#define UDMA_BAD_CHECKSUM 2 // Everything arrives, but the drive says it's wrong
#define UDMA_STUCK        3 // Nothing arrives, the drive waits forever
#define UDMA_BUS_ERROR    4 // The controller can't write to the RAM

extern FakeDrive drives[2];
extern uint8_t   udmaTimings[2]; // Of the controller for each drive

// A hard drive as master and a DVD drive as slave
void             resetDrives(void);
uint8_t*         getFakeSector(FakeDrive* drive, uint64_t number); // Zeros if it's a new one

uint8_t          fakeInputByte(uint16_t port);
uint16_t         fakeInputWord(uint16_t port);
void             fakeOutputByte(uint16_t port, uint8_t value);
void             fakeOutputWord(uint16_t port, uint16_t value);
void             fakeOutputDword(uint16_t port, uint32_t value);

#endif /* TESTS_FAKEDRIVE_H_ */
