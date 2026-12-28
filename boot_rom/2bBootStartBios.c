/*

 ***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************

    2003-04-27 hamtitampti

 */

#include "2bload.h"
#include "lpcmod_v1.h"
#include "memory_layout.h"
#include "sha1.h"
#include "smc.h"
#include "unpack.h"

/* -------------------------  Main Entry for after the ASM sequences ------------------------ */
// do not change this, this is linked to many many scipts

#define CROMWELL_Memory_pos       CODE_LOC_START
#define CROMWELL_Memory_size      0x400000 // The video memory comes after it
#define PROGRAMM_Memory_2bl       0x00100000
#define CROMWELL_compress_temploc 0x02000000
#define compressed_image_start    (BL_END_ADDR + 0x18) // Start offset is just after 20 bytes SHA1 + binsize(unsigned int)

#define SHA1Length 20

extern void BootStartBiosLoader(void) {
    const uint16_t     modchipreg       = MODCHIP_ID_REG;
    const uint16_t     xodusreg         = XODUS_CONTROL;
    const uint16_t     xblastreg        = XBLAST_CONTROL;
    uint32_t           cromwellidentify = 1;

    uint8_t            sysID, bankReg;

    struct SHA1Context context;
    uint8_t            SHA1_result[SHA1Length];

    uint8_t            bootloaderChecksum[SHA1Length];
    uint32_t           bootloadersize;

    uint8_t            compressedKernelChecksum[SHA1Length];
    uint32_t           loadretry;
    uint32_t           compressed_image_size;

    extern int         _size_code_2bl;
    const uint32_t     boot_ver = BootloaderVersion1;


    // Get data put there by imagebld
    memcpy(&bootloaderChecksum[0], (void*)PROGRAMM_Memory_2bl, SHA1Length);
    memcpy(&bootloadersize, (void*)(PROGRAMM_Memory_2bl + SHA1Length), sizeof(uint32_t));

    // Check reported size against actual size of data in RAM (excluding bss)
    if (bootloadersize != (int)&_size_code_2bl - PROGRAMM_Memory_2bl) {
        goto kill;
    }

    // Check SHA1 of 2bl code in RAM.
    SHA1Reset(&context);
    SHA1Input(&context, (void*)(PROGRAMM_Memory_2bl + SHA1Length + sizeof(uint32_t)), bootloadersize - SHA1Length - sizeof(uint32_t));
    SHA1Result(&context, SHA1_result);

    // Avoid further 2bl execution if mismatch. Avoid potential freeze.
    if (memcmp(&bootloaderChecksum[0], &SHA1_result[0], SHA1Length)) {
        // Bad, the checksum does not match, but we can nothing do now. Hope we'll jump successfully to "kill"!
        goto kill;
    }
    // HEHE, the Image we copy'd into ram is SHA-1 hash identical, this is Optimum
    // Sets the Graphics Card to 60 MB start address
    (*(uint32_t*)0xFD600800) = FB_START;

    // Lets go, we have finished, the Most important Startup, we have now a valid Micro-loder im Ram
    // we are quite happy now

    for (loadretry = 0; loadretry < 10; loadretry++) {
        // Copy From Flash To RAM
        // Copy Kernel SHA-1 checksum
        memcpy(&compressedKernelChecksum[0], (void*)(LPCFlashadress + BL_END_ADDR), SHA1Length); // Kernel data always starts at offset BL_END_ADDR in flash.
        memcpy(&compressed_image_size, (void*)(LPCFlashadress + BL_END_ADDR + SHA1Length), sizeof(uint32_t));

        // Arbitrary size validation
        if (compressed_image_size < 50000 || compressed_image_size > (256 * 1024 - compressed_image_start - (4 * 1024))) {
            goto kill;
        }

        // Copy GZipped Kernel
        memcpy((void*)CROMWELL_compress_temploc, (void*)(LPCFlashadress + compressed_image_start), compressed_image_size);

        // Lets Look, if we have got a Valid thing from Flash
        SHA1Reset(&context);
        SHA1Input(&context, (void*)(CROMWELL_compress_temploc), compressed_image_size);
        SHA1Result(&context, SHA1_result);


        if (memcmp(&compressedKernelChecksum[0], SHA1_result, SHA1Length) == 0) {
            // The Checksum is good
            memset((void*)CROMWELL_Memory_pos, 0x00, CROMWELL_Memory_size);
            if (unpackGzip((uint8_t*)CROMWELL_compress_temploc, compressed_image_size, (uint8_t*)CROMWELL_Memory_pos, CROMWELL_Memory_size) == 0) {
                continue; // Damaged, try again
            }
            // We start the Cromwell immediatly

            // This is a config bit in Cromwell, telling the Cromwell, that it is a Cromwell and not a Xromwell
            // Will be cromwell_config in Cromwell
            memcpy((void*)(CROMWELL_Memory_pos + 0x20), &cromwellidentify, sizeof(cromwellidentify));
            // Will be cromwell_retryload in Cromwell
            memcpy((void*)(CROMWELL_Memory_pos + 0x20 + sizeof(cromwellidentify)), &loadretry, sizeof(loadretry));
            // Will be cromwell_2blversion in Cromwell
            memcpy((void*)(CROMWELL_Memory_pos + 0x20 + sizeof(cromwellidentify) + sizeof(loadretry)), &boot_ver, sizeof(boot_ver));
            // Will be cromwell_2blsize in Cromwell
            memcpy((void*)(CROMWELL_Memory_pos + 0x20 + sizeof(cromwellidentify) + sizeof(loadretry) + sizeof(boot_ver)), &bootloadersize, sizeof(bootloadersize));

            // We now jump to the cromwell, Good bye 2bl loader
            // This means: jmp CROMWELL_Memory_pos == 0x03800000
            __asm __volatile__(
                "cld\n"
                "ljmp $0x10, $0x03800000\n");
            // We are not Longer here
            break;
        }
    }

    // Bad, we did not get a valid image to RAM
kill:

    // Compatible modchip?
    __asm__ __volatile__("inb %w1,%0" : "=a"(sysID) : "Nd"(modchipreg));

    if (sysID == MODCHIP_ID_V1 || sysID == MODCHIP_ID_V1_PRE_EDITION || sysID == MODCHIP_ID_XT) {
        // On OS bank? (or close enough)
        __asm__ __volatile__("inb %w1,%0" : "=a"(bankReg) : "Nd"(xodusreg));
        if (bankReg == 0x0C) {
            // Boot 512KB bank
            __asm__("out %%al, %%dx" : : "a"(BNK512), "d"(xblastreg));
            while (smcWrite(SMC_REG_POWER, SMC_POWER_RESET) != ERR_SUCCESS)
                ; // Nothing else can be done here, so try until it works
            while (1)
                ;
        }
    }

    // Power_cycle
    while (smcWrite(SMC_REG_POWER, SMC_POWER_CYCLE) != ERR_SUCCESS)
        ;
    while (1)
        ;
}
