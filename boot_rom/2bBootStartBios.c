// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * 2003-04-27 hamtitampti
 *
 * The loader. 2bBootStartup.S copies it from flash to RAM and starts it. It unpacks XBlast OS and starts that.
 */

#include "2bload.h"
#include "ModchipRegisters.h"
#include "gpu.h"
#include "memory_layout.h"
#include "sha1.h"
#include "smc.h"
#include "unpack.h"
#include <stdbool.h>

#define KB 1024

#define ROM_SIZE     (256 * KB)
#define ROM_RESERVED (4 * KB) // The settings, at the end

#define OS_MIN_SIZE    50000 // Of the compressed one, anything smaller is a mistake
#define OS_MAX_SIZE    (ROM_SIZE - ROM_RESERVED - BL_END_ADDR - sizeof(HashedSize))
#define OS_MEMORY_SIZE (4096 * KB) // The video memory comes after it
#define OS_START_MODE  0x20        // See BootStartup.S

#define READ_TRIES 10

// The image builder writes it before the loader and before the compressed OS
typedef struct {
    uint8_t  hash[SHA1HashSize];
    uint32_t size;
} HashedSize;

extern uint8_t _size_code_2bl; // The linker puts it where the loader ends

static bool    isHashRight(const uint8_t expected[SHA1HashSize], const uint8_t* data, uint32_t size) {
    SHA1Context context;
    uint8_t     hash[SHA1HashSize];

    SHA1Reset(&context);
    SHA1Input(&context, data, size);
    SHA1Result(&context, hash);
    return memcmp(hash, expected, sizeof(hash)) == 0;
}

// The copy in RAM. Its size includes the HashedSize.
static bool isLoaderGood(void) {
    HashedSize loader;

    memcpy(&loader, (void*)LOADER_START, sizeof(loader));
    return loader.size == (uint32_t)&_size_code_2bl - LOADER_START &&
           isHashRight(loader.hash, (uint8_t*)LOADER_START + sizeof(loader), loader.size - sizeof(loader));
}

// From flash to CODE_LOC_START. Tries again if something was read wrong.
static bool loadOS(void) {
    const uint8_t* flash = (uint8_t*)(LPC_FLASH_ADDRESS + BL_END_ADDR);
    HashedSize     os;

    for (int i = 0; i < READ_TRIES; i++) {
        memcpy(&os, flash, sizeof(os));
        if (os.size < OS_MIN_SIZE || os.size > OS_MAX_SIZE) {
            return false;
        }

        memcpy((void*)COMPRESSED_OS, flash + sizeof(os), os.size);
        if (isHashRight(os.hash, (uint8_t*)COMPRESSED_OS, os.size)) {
            memset((void*)CODE_LOC_START, 0, OS_MEMORY_SIZE);
            if (unpackLZMA((uint8_t*)COMPRESSED_OS, os.size, (uint8_t*)CODE_LOC_START, OS_MEMORY_SIZE) != 0) {
                return true;
            }
        }
    }
    return false;
}

static bool isOnOSBank(void) {
    const uint8_t id = IoInputByte(MODCHIP_ID_REG);

    if (id != MODCHIP_ID_V1 && id != MODCHIP_ID_V1_PRE_EDITION && id != MODCHIP_ID_XT) {
        return false;
    }
    return IoInputByte(XODUS_CONTROL) == 0x0C; // Or close enough
}

static void __attribute__((noreturn)) restart(uint8_t command) {
    while (smcWrite(SMC_REG_POWER, command) != ERR_SUCCESS)
        ; // Nothing else can be done here, so try until it works
    while (1)
        ;
}

void BootStartBiosLoader(void) {
    if (isLoaderGood()) {
        gpuWrite(PCRTC_START, FB_START);
        if (loadOS()) {
            // Tells XBlast that it was started from flash (ROM) and not as an XBE. It reads it into start_mode.
            *(uint32_t*)(CODE_LOC_START + OS_START_MODE) = 1;
            startOS();
        }
    }

    // XBlast OS is damaged. Try the BIOS in the 512KB bank.
    if (isOnOSBank()) {
        IoOutputByte(XBLAST_CONTROL, BNK512);
        restart(SMC_POWER_RESET);
    }
    restart(SMC_POWER_CYCLE);
}
