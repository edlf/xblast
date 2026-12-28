/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#include "RamTestMenuActions.h"
#include "BootEEPROM.h"
#include "BootVideo.h"
#include "FlashUi.h"
#include "MenuActions.h"
#include "boot.h"
#include "consts.h"
#include "cpu.h"
#include "drivers/usb/sys/BootUSB.h"
#include "drivers/usb/sys/xpad.h"
#include "lib/cromwell/cromString.h"
#include "lib/cromwell/cromSystem.h"
#include "lib/ramtest/ramtestEngine.h"
#include "lib/ramtest/ramtestStandalone.h"
#include "lib/time/timeManagement.h"
#include "memory_layout.h"
#include "pci.h"
#include "string.h"
#include "xblast/PowerManagement.h"
#include "xblast/menu/misc/ConfirmDialog.h"
#include "xblast/menu/misc/ProgressBar.h"
#include <stdlib.h>

#define MB           (1024 * 1024)
#define HOLD_MS      2000 // Way past the 64ms in which RAM has to be refreshed
#define SHOWN_FAULTS 4    // More would run into the progress bar at 480 lines

#define HOST_BRIDGE_RAM_LIMIT 0x84                                // Highest RAM address the host bridge decodes
#define NV_PFB_CFG0           (*(volatile uint32_t*)(0xFD100200)) // Memory controller, enables the second rank

#define MSR_MTRR_PHYSMASK0 0x201 // How much RAM from address 0 is cached
#define MSR_MTRR_DEF_TYPE  0x2FF
#define MTRR_MASK_64MB     0xFC000800
#define MTRR_MASK_256MB    0xF0000800

// Nothing uses this part of the RAM, see docs/Memorymap.txt
#define FREE_RAM_START KERNEL_PM_CODE
#define FREE_RAM_END   MAX_INITRD_END

static bool drawProgress;

bool        ramtestProgress(uint32_t step, uint32_t done, uint32_t total, const RamTestResult* result) {
    if (drawProgress == false) {
        return false;
    }
    DisplayProgressBar(done, total, COLOR_PURPLE);
    cromwellLoop();
    return risefall_xpad_BUTTON(TRIGGER_XPAD_KEY_B) == 1 || risefall_xpad_STATE(XPAD_STATE_BACK) == 1;
}

bool ramtestHold(uint32_t ms) {
    wait_ms(ms);
    return false;
}

// Only the first 128MB are cached normally. The rest takes minutes to test without cache.
static uint32_t setCachedRamMask(uint32_t mask) {
    uint32_t flags;
    uint32_t oldMask, high;

    asm volatile("pushfl; popl %0; cli" : "=r"(flags) : : "memory");
    cache_disable();
    asm volatile("wrmsr" : : "c"(MSR_MTRR_DEF_TYPE), "a"(0), "d"(0));
    asm volatile("rdmsr" : "=a"(oldMask), "=d"(high) : "c"(MSR_MTRR_PHYSMASK0));
    asm volatile("wrmsr" : : "c"(MSR_MTRR_PHYSMASK0), "a"(mask), "d"(high));
    asm volatile("wbinvd" : : : "memory");
    asm volatile("wrmsr" : : "c"(MSR_MTRR_DEF_TYPE), "a"(0x800), "d"(0));
    cache_enable();
    asm volatile("pushl %0; popfl" : : "r"(flags) : "memory", "cc");
    return oldMask;
}

// Mostly used to check RAM upgrades, so it always gives a result for each chip, no matter what was detected.
static void testUpperRam(uint32_t startMB, uint32_t endMB) {
    RamRange      range = {startMB * MB, endMB * MB};
    RamTestResult result;
    uint32_t      mirrored;
    bool          stopped = false;
    void*         buffer  = malloc(128);

    // Where a chip does not answer, the lower 64MB can answer instead. XBlast OS is running there, so nothing may
    // be written for that chip. There is also nothing left to test, it already failed.
    mirrored              = ramtestFindMirroredChips(((uint32_t)buffer + 63) & ~63, range.start, range.end);
    free(buffer);

    memset(&result, 0, sizeof(result));
    if (mirrored != RAMTEST_ALL_CHIPS) {
        // Cache lines hold data of two chips. If one of them has to be skipped it can not go through the cache,
        // or old data would be written back for it. That makes the test a lot slower.
        uint32_t cachedMask = setCachedRamMask(mirrored ? MTRR_MASK_64MB : MTRR_MASK_256MB);

        printk("\n           Hold 'B' or 'Back' to stop (keyboard: Esc).\n");
        drawProgress = true;
        stopped      = ramtestRun(&range, 1, RAMTEST_ALL_CHIPS & ~mirrored, HOLD_MS, &result);
        setCachedRamMask(cachedMask); // Also writes back what is still cached, has to come before lowering the RAM limit
    }

    if (stopped) {
        printk("\n           Stopped, the results are incomplete.");
    }
    for (uint32_t chip = 0; chip < RAMTEST_CHIPS; chip++) {
        uint32_t errors = 0;
        for (uint32_t segment = 0; segment < RAMTEST_SEGMENTS; segment++) {
            errors += result.chipErrors[segment][chip];
        }
        if (mirrored & (1 << chip)) {
            printk("\n           RAM chip %u : Failed (no answer, got the lower RAM)", chip + 1);
        } else if (errors) {
            printk("\n           RAM chip %u : Failed (%u errors)", chip + 1, errors);
        } else {
            printk("\n           RAM chip %u : %s", chip + 1, stopped ? "No errors so far" : "Success");
        }
    }
    for (uint32_t i = 0; i < result.faultCount && i < SHOWN_FAULTS; i++) {
        printk("\n               Fail at 0x%08X. Expected 0x%08X. Actual 0x%08X", result.faults[i].address, result.faults[i].expected, result.faults[i].actual);
    }
}

void showMemTest(void* ignored) {
    uint32_t ramLimit = PciReadDword(BUS_0, DEV_0, FUNC_0, HOST_BRIDGE_RAM_LIMIT);

    UiHeader("128MB RAM test");

    // The RAM may not have been detected because it is bad, so test it anyway
    if (ramLimit < 128 * MB - 1) {
        PciWriteDword(BUS_0, DEV_0, FUNC_0, HOST_BRIDGE_RAM_LIMIT, 128 * MB - 1);
    }

    testUpperRam(64, 128);

    PciWriteDword(BUS_0, DEV_0, FUNC_0, HOST_BRIDGE_RAM_LIMIT, ramLimit);

    UIFooter();
}

void showMemTest256(void* ignored) {
    uint32_t ramLimit   = PciReadDword(BUS_0, DEV_0, FUNC_0, HOST_BRIDGE_RAM_LIMIT);
    uint32_t rankConfig = NV_PFB_CFG0;

    UiHeader("256MB RAM test");

    PciWriteDword(BUS_0, DEV_0, FUNC_0, HOST_BRIDGE_RAM_LIMIT, 256 * MB - 1);
    NV_PFB_CFG0 = 0x03070103; // Enable 2nd rank, if not enabled already

    testUpperRam(128, 256);

    NV_PFB_CFG0 = rankConfig;
    PciWriteDword(BUS_0, DEV_0, FUNC_0, HOST_BRIDGE_RAM_LIMIT, ramLimit);

    UIFooter();
}

// First block without errors, looking up from start or down from end. Returns 0 if there is none.
static uint32_t findGoodBlock(uint32_t start, uint32_t end, bool fromEnd) {
    while (start < end) {
        RamRange      range;
        RamTestResult result;

        range.start = fromEnd ? end - RAMTEST_BLOCK_SIZE : start;
        range.end   = range.start + RAMTEST_BLOCK_SIZE;
        memset(&result, 0, sizeof(result));
        ramtestRun(&range, 1, RAMTEST_ALL_CHIPS, 0, &result);
        if (result.errors == 0) {
            return range.start;
        }

        if (fromEnd) {
            end -= RAMTEST_BLOCK_SIZE;
        } else {
            start += RAMTEST_BLOCK_SIZE;
        }
    }
    return 0;
}

// Nothing may write to RAM behind the back of the test
static void stopBusMasters(void) {
    static const uint8_t devices[] = {2, 3, 4, 5, 6, 9}; // USB, USB, network, APU, AC97, IDE

    for (uint32_t i = 0; i < sizeof(devices); i++) {
        uint32_t command = PciReadDword(BUS_0, devices[i], FUNC_0, 0x04);
        PciWriteDword(BUS_0, devices[i], FUNC_0, 0x04, command & 0x0000FFFB); // The upper half is the status, writing 1 clears it
    }
}

static void startFullRamTest(void) {
    RamTestParams params;
    uint32_t      block, fbStart;

    drawProgress      = false;
    block             = findGoodBlock(FREE_RAM_START, FREE_RAM_END, false);
    params.otherBlock = block ? findGoodBlock(block + RAMTEST_BLOCK_SIZE, FREE_RAM_END, true) : 0;
    if (params.otherBlock == 0) {
        UiHeader("Full RAM test");
        printk("\n           Too many errors, no good RAM to run the test from.");
        UIFooter();
        return;
    }

    if (canPowerDown() == false || SaveXBlastOSSettings() == false) {
        return;
    }
    assertWriteEEPROM();

    // Use the framebuffer that is active now, its size depends on the video mode
    fbStart          = vmode.m_dwFrameBufferStart & 0x0FFFFFFF;
    params.ramSize   = xbox_ram * MB;
    params.fbPixels  = vmode.m_dwFrameBufferStart;
    params.fbWidth   = vmode.width;
    params.fbHeight  = vmode.height;
    params.fbStride  = vmode.width * 4;
    params.fbMarginX = vmode.xmargin;
    params.fbMarginY = vmode.ymargin;
    params.fbStart   = fbStart;
    params.fbEnd     = fbStart + params.fbStride * params.fbHeight;

    BootStopUSB();
    asm volatile("cli");
    stopBusMasters();
    if (xbox_ram > 128) {
        setCachedRamMask(MTRR_MASK_256MB);
    }

    memset((void*)block, 0, RAMTEST_BLOCK_SIZE);
    memcpy((void*)block, ramtestStandaloneStart, ramtestStandaloneEnd - ramtestStandaloneStart);
    asm volatile("wbinvd\n\t"
                 "jmp *%1" : : "a"(&params), "d"(block) : "memory");
    __builtin_unreachable();
}

void showFullRamTest(void* ignored) {
    if (ConfirmDialog("Test all RAM? Ends with a reboot.")) {
        startFullRamTest();
    }
}
