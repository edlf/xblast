// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef TESTS_FAKEFLASH_H_
#define TESTS_FAKEFLASH_H_

#include <stdbool.h>
#include <stdint.h>

// Where the banks of a modchip are in its chip
#define BANK512_START 0x00000
#define BANK256_START 0x80000
#define BANKOS_START  0xC0000

#define FLASH_SIZE        (1024 * 1024)
#define XENIUM_FLASH_SIZE (2 * 1024 * 1024)
#define X3_FLASH_SIZE     (2 * 1024 * 1024)
#define MAX_FLASH_SIZE    (16 * 1024 * 1024) // Of a Modxo

// A flash chip that understands the same commands as real ones. Set by resetFlash(), can be changed after.
typedef struct {
    uint32_t size;
    bool     isWriteProtected; // Ignores all commands, so it can't be identified either
    bool     sectorErase;      // The erase commands that work. 28xxx chips only have blockErase.
    bool     blockErase;
    bool     chipErase;
    uint32_t sectorSize;       // 4KB, or 64KB on chips without small sectors
    int      brokenByte;       // Can't be written, if not negative
    int      stuckByte;        // Can't be erased, if not negative
    bool     staysBusy;        // Until it's reset, once one of these fails
    bool     isStatusUnsteady; // Looks ready once during each erase, too early
    uint32_t readTime;         // In ms, how long each read takes

    // Sharp 28xxx chips have other commands, and report what went wrong
    bool     is28xxx;
    bool     hasNoVpp; // The 5V that erasing and writing need
    bool     isLocked;

    // 2MB behind the bank register of a Xenium. The commands are at other addresses.
    bool     isXenium;
    bool     isRecoverySticky; // Xenium: the first bank selected after the recovery one is ignored
    bool     hasOtherLED;      // Xenium: its LED register doesn't return the usual value
    bool     hasMacronixChip;  // Xenium: with the same flash chip from Macronix
    bool     hasOtherChip;     // Xenium: with a flash chip that isn't in flashtypes.h
    bool     isBankStuck;      // Xenium: the bank register can be read, but not changed
    uint32_t lostReads;        // Xenium: the next ones of the recovery bank return 0xFF

    // Behind the registers of a Modxo. Can't be read while it erases or writes.
    bool     isModxo;
    bool     isTSOP; // Modxo: it's there, but the console was started from the TSOP
} FakeFlash;

extern FakeFlash flash;
extern uint8_t   flashMemory[MAX_FLASH_SIZE]; // Only the first MB is used by other chips
extern uint8_t   xeniumBank;                  // Its registers
extern uint8_t   xeniumLED;
extern uint8_t   modxoBank;
extern uint32_t  flashEraseCount;
extern uint32_t  flashReadCount;

// A 29xxx chip of 1MB, 4KB sectors, and different content in every bank.
void             resetFlash(void);

// The 2MB chip of a Xenium, with different content in every 64KB. The console was started from this bank.
void             resetXeniumFlash(uint8_t bootBank);

// The chip of a Modxo, with different content in every 64KB
void             resetModxoFlash(uint8_t bootBank, uint32_t size);

#endif /* TESTS_FAKEFLASH_H_ */
