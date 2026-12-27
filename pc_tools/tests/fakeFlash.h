#ifndef TESTS_FAKEFLASH_H_
#define TESTS_FAKEFLASH_H_

#include <stdbool.h>

// Where the banks of a modchip are in its chip
#define BANK512_START 0x00000
#define BANK256_START 0x80000
#define BANKOS_START  0xC0000

// A flash chip that replaces FlashLowLevel.c. Set by resetFlash(), can be changed after.
typedef struct {
    unsigned int size;
    bool         isWriteProtected; // Can't be identified either
    bool         sectorErase;      // The erase commands that work
    bool         blockErase;
    bool         chipErase;
    unsigned int sectorSize; // 4KB, or 64KB on chips without small sectors
    int          brokenByte; // Can't be written, if not negative
} FakeFlash;

extern FakeFlash     flash;
extern unsigned char flashMemory[1024 * 1024];
extern unsigned int  flashEraseCount;

// 1MB, 4KB sectors, and different content in every bank.
void                 resetFlash(void);

#endif /* TESTS_FAKEFLASH_H_ */
