#ifndef TESTS_FAKEFLASH_H_
#define TESTS_FAKEFLASH_H_

#include <stdbool.h>

// Where the banks of a modchip are in its chip
#define BANK512_START 0x00000
#define BANK256_START 0x80000
#define BANKOS_START  0xC0000

#define FLASH_SIZE        (1024 * 1024)
#define XENIUM_FLASH_SIZE (2 * 1024 * 1024)

// A flash chip that understands the same commands as real ones. Set by resetFlash(), can be changed after.
typedef struct {
    unsigned int size;
    bool         isWriteProtected; // Ignores all commands, so it can't be identified either
    bool         sectorErase;      // The erase commands that work. 28xxx chips only have blockErase.
    bool         blockErase;
    bool         chipErase;
    unsigned int sectorSize; // 4KB, or 64KB on chips without small sectors
    int          brokenByte; // Can't be written, if not negative

    // Sharp 28xxx chips have other commands, and report what went wrong
    bool         is28xxx;
    bool         hasNoVpp; // The 5V that erasing and writing need
    bool         isLocked;

    // 2MB behind the bank register of a Xenium. The commands are at other addresses.
    bool         isXenium;
    bool         isRecoverySticky; // Xenium: the first bank selected after the recovery one is ignored
} FakeFlash;

extern FakeFlash     flash;
extern unsigned char flashMemory[XENIUM_FLASH_SIZE]; // Only the first MB is used by other chips
extern unsigned char xeniumBank;                     // Its registers
extern unsigned char xeniumLED;
extern unsigned int  flashEraseCount;

// A 29xxx chip of 1MB, 4KB sectors, and different content in every bank.
void                 resetFlash(void);

// The 2MB chip of a Xenium, with different content in every 64KB. The console was started from this bank.
void                 resetXeniumFlash(unsigned char bootBank);

#endif /* TESTS_FAKEFLASH_H_ */
