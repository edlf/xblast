/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************

 */

#include "BootInterrupts.h"
#include "BootVideo.h"
#include "cpu.h"
#include "drivers/usb/sys/BootUSB.h"
#include "i2c.h"
#include "ioports.h"
#include "lib/time/timeManagement.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/modchip/BootLPCMod.h"

static volatile int nCountInterruptsSmc;
typedef struct { // inside an 8-byte protected mode interrupt vector
    uint16_t m_wHandlerHighAddressLow16;
    uint16_t m_wSelector;
    uint16_t m_wType;
    uint16_t m_wHandlerLinearAddressHigh16;
} ts_pm_interrupt;

volatile TRAY_STATE traystate;

volatile int        nInteruptable = 0;

// interrupt service stubs defined in BootStartup.S
extern void         IntHandlerTimer0(void);
extern void         IntHandlerI2C(void);
extern void         IntHandlerSmc(void);
extern void         IntHandlerIde(void);
extern void         IntHandlerUnused(void);

extern void         IntHandler1(void);
extern void         IntHandler2(void);
extern void         IntHandler3(void);
extern void         IntHandler4(void);
extern void         IntHandler5(void);
extern void         IntHandler6(void);
extern void         IntHandler7(void);
extern void         IntHandler8(void);
extern void         IntHandler9(void);
extern void         IntHandler10(void);
extern void         IntHandler13(void);
extern void         IntHandler15(void);

extern void         IntHandlerException0(void);
extern void         IntHandlerException1(void);
extern void         IntHandlerException2(void);
extern void         IntHandlerException3(void);
extern void         IntHandlerException4(void);
extern void         IntHandlerException5(void);
extern void         IntHandlerException6(void);
extern void         IntHandlerException7(void);
extern void         IntHandlerException8(void);
extern void         IntHandlerException9(void);
extern void         IntHandlerExceptionA(void);
extern void         IntHandlerExceptionB(void);
extern void         IntHandlerExceptionC(void);
extern void         IntHandlerExceptionD(void);
extern void         IntHandlerExceptionE(void);
extern void         IntHandlerExceptionF(void);
extern void         IntHandlerException10(void);

// structure defining our ISRs

typedef struct
{
    uint8_t  m_bInterruptCpu;
    uint32_t m_dwpVector;
} ISR_PREP;

static const ISR_PREP isrprep[] =
    {
        {0x00,  (uint32_t)IntHandlerException0},
        {0x01,  (uint32_t)IntHandlerException1},
        {0x02,  (uint32_t)IntHandlerException2},
        {0x03,  (uint32_t)IntHandlerException3},
        {0x04,  (uint32_t)IntHandlerException4},
        {0x05,  (uint32_t)IntHandlerException5},
        {0x06,  (uint32_t)IntHandlerException6},
        {0x07,  (uint32_t)IntHandlerException7},
        {0x08,  (uint32_t)IntHandlerException8},
        {0x09,  (uint32_t)IntHandlerException9},
        {0x0a,  (uint32_t)IntHandlerExceptionA},
        {0x0b,  (uint32_t)IntHandlerExceptionB},
        {0x0c,  (uint32_t)IntHandlerExceptionC},
        {0x0d,  (uint32_t)IntHandlerExceptionD},
        {0x0e,  (uint32_t)IntHandlerExceptionE},
        {0x0f,  (uint32_t)IntHandlerExceptionF},
        {0x10, (uint32_t)IntHandlerException10},

        // interrupts from PIC1
        {0x20,      (uint32_t)IntHandlerTimer0},
        {0x21,           (uint32_t)IntHandler1},
        {0x22,           (uint32_t)IntHandler2},
        {0x23,           (uint32_t)IntHandler3},
        {0x24,           (uint32_t)IntHandler4},
        {0x25,           (uint32_t)IntHandler5},
        {0x26,           (uint32_t)IntHandler6},
        {0x27,           (uint32_t)IntHandler7},

        // interrupts from PIC 2
        {0x70,           (uint32_t)IntHandler8},
        {0x71,           (uint32_t)IntHandler9},
        {0x72,          (uint32_t)IntHandler10},
        {0x73,         (uint32_t)IntHandlerI2C},
        {0x74,         (uint32_t)IntHandlerSmc},
        {0x75,          (uint32_t)IntHandler13},
        {0x76,         (uint32_t)IntHandlerIde},
        {0x77,          (uint32_t)IntHandler15},

        {   0,                               0}
};

void BootInterruptsWriteIdt(void) {

    volatile ts_pm_interrupt *ptspmi = (volatile ts_pm_interrupt *)(0xb0000); // ie, start of IDT area
    int                       n, n1 = 0;

    // init storage used by ISRs

    BIOS_TICK_COUNT     = 0;
    nCountInterruptsSmc = 0;
    traystate           = ETS_NOTHING;

    // set up default exception, interrupt vectors to dummy stubs
    for (n = 0; n < 0x100; n++) // have to do 256
    {
        ptspmi[n].m_wSelector = 0x10;
        ptspmi[n].m_wType     = 0x8e00;       // interrupt gate, 32-bit
        if (n == isrprep[n1].m_bInterruptCpu) // is it next on our prep list?  If so, stick it in
        {
            ptspmi[n].m_wHandlerHighAddressLow16    = (uint16_t)isrprep[n1].m_dwpVector;
            ptspmi[n].m_wHandlerLinearAddressHigh16 = (uint16_t)(((uint32_t)isrprep[n1].m_dwpVector) >> 16);
            n1++;
        } else // otherwise default handler (pretty useless, but will catch it)
        {
            ptspmi[n].m_wHandlerHighAddressLow16    = (uint16_t)((uint32_t)IntHandlerUnused);
            ptspmi[n].m_wHandlerLinearAddressHigh16 = (uint16_t)(((uint32_t)IntHandlerUnused) >> 16);
        }
    }

    // set up the Programmable Inetrrupt Controllers

    IoOutputByte(0x20, 0x15); // master PIC setup
    IoOutputByte(0x21, 0x20); // base interrupt vector address
    IoOutputByte(0x21, 0x04); // am master, INT2 is hooked to slave
    IoOutputByte(0x21, 0x01); // x86 mode, normal EOI
    IoOutputByte(0x21, 0x00); // enable all ints

    IoOutputByte(0xa0, 0x15); // slave PIC setup
    IoOutputByte(0xa1, 0x70); // base interrupt vector address
    IoOutputByte(0xa1, 0x02); // am slave, hooked to INT2 on master
    IoOutputByte(0xa1, 0x01); // x86 mode normal EOI

    if (isXBE() == false) {
        IoOutputByte(0xa1, 0x00); // enable int14(IDE) int12(SMI)
    } else {
        IoOutputByte(0xa1, 0xaf);
    }

    // enable interrupts
    intel_interrupts_on();
}


///////////////////////////////////////////
//
// ISRs


void IntHandlerCSmc(void) {
    uint8_t  bStatus, nBit = 0;
    uint32_t temp;
    uint8_t  temp_AV_mode;

    nCountInterruptsSmc++;

    temp = IoInputWord(0x8000);
    if (temp != 0x0) {
        IoOutputWord(0x8000, temp);
    }

    if (ReadfromSMBus(0x10, 0x11, 1, &temp) != ERR_SUCCESS) { // Query PIC for interrupt reason
        return;
    }
    bStatus = temp;

    debugSPIPrintInt("\n\nreturn byte : 0x%02X\n\n", bStatus);
    // we do nothing, if there is not Interrupt reason
    if (bStatus == 0x0) {
        return;
    }

    while (nBit < 7) {
        if (bStatus & 1) {
            uint8_t b = 0x04;
            switch (nBit) {
            case 0: // POWERDOWN EVENT
                debugSPIPrintInt("SMC Interrupt %d: Powerdown\n", nCountInterruptsSmc);
                I2CTransmitWord(0x10, 0x0200);
                I2CTransmitWord(0x10, 0x0100 | b);
                I2CTransmitWord(0x10, 0x0500 | b);
                I2CTransmitWord(0x10, 0x0600 | b);
                I2CTransmitWord(0x10, 0x0900 | b);
                I2CTransmitWord(0x10, 0x0a00 | b);
                I2CTransmitWord(0x10, 0x0b00 | b);
                I2CTransmitWord(0x10, 0x0d00 | b);
                I2CTransmitWord(0x10, 0x0e00 | b);
                I2CTransmitWord(0x10, 0x0f00 | b);
                I2CTransmitWord(0x10, 0x1000 | b);
                I2CTransmitWord(0x10, 0x1200 | b);
                I2CTransmitWord(0x10, 0x1300 | b);
                I2CTransmitWord(0x10, 0x1400 | b);
                I2CTransmitWord(0x10, 0x1500 | b);
                I2CTransmitWord(0x10, 0x1600 | b);
                I2CTransmitWord(0x10, 0x1700 | b);
                I2CTransmitWord(0x10, 0x1800 | b);
                break;

            case 1: // CDROM TRAY IS NOW CLOSED
                traystate = ETS_CLOSED;
                debugSPIPrintInt("SMC Interrupt %d: CDROM Tray now Closed\n", nCountInterruptsSmc);
                DVD_TRAY_STATE = DVD_CLOSED;
                break;

            case 2: // CDROM TRAY IS STARTING OPENING
                traystate      = ETS_OPEN_OR_OPENING;
                DVD_TRAY_STATE = DVD_OPENING;
                I2CTransmitWord(0x10, 0x0d02);
                debugSPIPrintInt("SMC Interrupt %d: CDROM starting opening\n", nCountInterruptsSmc);
                break;

            case 3: // AV CABLE HAS BEEN PLUGGED IN

                temp_AV_mode = I2CTransmitByteGetReturn(0x10, 0x04);
                // Compare to global variable
                if (VIDEO_AV_MODE != temp_AV_mode) {
                    VIDEO_AV_MODE = 0xff;
                    wait_ms_blocking(30);
                    VIDEO_AV_MODE = temp_AV_mode;
                    BootVgaInitializationKernelNG((CURRENT_VIDEO_MODE_DETAILS *)&vmode);
                    wait_ms_blocking(200);
                    BootVgaInitializationKernelNG((CURRENT_VIDEO_MODE_DETAILS *)&vmode);
                }
                break;

            case 4: // AV CABLE HAS BEEN UNPLUGGED
                debugSPIPrintInt("SMC Interrupt %d: AV cable unplugged\n", nCountInterruptsSmc);
                VIDEO_AV_MODE = 0xff;
                break;

            case 5: // BUTTON PRESSED REQUESTING TRAY OPEN
                traystate = ETS_OPEN_OR_OPENING;
                I2CTransmitWord(0x10, 0x0d04);
                I2CTransmitWord(0x10, 0x0c00);
                debugSPIPrintInt("SMC Interrupt %d: CDROM tray opening by Button press\n", nCountInterruptsSmc);
                bStatus &= ~0x02; // kill possibility of conflicting closing report
                break;

            case 6: // CDROM TRAY IS STARTING CLOSING
                traystate      = ETS_CLOSING;
                DVD_TRAY_STATE = DVD_CLOSING;
                debugSPIPrintInt("SMC Interrupt %d: CDROM tray starting closing\n", nCountInterruptsSmc);
                break;
            }
        }
        nBit++;
        bStatus >>= 1;
    }
}

void IntHandlerCIde(void) {
    if (!nInteruptable) {
        return;
    }

    IoInputByte(0x1f7);
    debugSPIPrintInt("IDE Interrupt\n");
}

void IntHandlerCI2C(void) {
    // Nothing to do, transfers are polled
}

void IntHandlerUnusedC(void) {
    if (!nInteruptable) {
        return;
    }
    debugSPIPrintInt("Unhandled Interrupt\n");
}


void IntHandlerUnusedC2(void) {
    if (!nInteruptable) {
        return;
    }

    debugSPIPrintInt("Unhandled Interrupt 2\n");
}


// this guy is getting called at 1000.15Hz, 1ms

void IntHandlerCTimer0(void) {
    BIOS_TICK_COUNT++;
    updateTime();
}


// USB interrupt

void IntHandler1C(void) {
    // Interrupt for OHCI controller located on 0xfed00000
    if (!nInteruptable) {
        return;
    }
    debugSPIPrintInt("USB Interrupt 1C\n");
    USBGetEvents();
}
void IntHandler9C(void) {
    // Interrupt for OHCI controller located on 0xfed08000
    if (!nInteruptable) {
        return;
    }
    debugSPIPrintInt("USB Interrupt 9C\n");
    USBGetEvents();
}


void IntHandler2C(void) {
    if (!nInteruptable) {
        return;
    }
    debugSPIPrintInt("Interrupt 2\n");
}

void IntHandler3VsyncC(void) // video VSYNC
{
    *((volatile uint32_t *)0xfd600100) = 0x1; // clear VSYNC int
}


void IntHandler4C(void) {
    if (!nInteruptable) {
        return;
    }
    debugSPIPrintInt("Interrupt 4\n");
}
void IntHandler5C(void) {
    if (!nInteruptable) {
        return;
    }
    debugSPIPrintInt("Interrupt 5\n");
}

void IntHandler6C(void) {

    debugSPIPrintInt("Interrupt 6\n");
}

void IntHandler7C(void) {
    if (!nInteruptable) {
        return;
    }
    debugSPIPrintInt("Interrupt 7\n");
}

void IntHandler8C(void) {
    debugSPIPrintInt("Interrupt 8\n");
}


void IntHandler10C(void) {
    if (!nInteruptable) {
        return;
    }
    debugSPIPrintInt("Interrupt 10\n");
}

void IntHandler13C(void) {
    debugSPIPrintInt("Interrupt 13\n");
}

void IntHandler15C(void) {
    if (!nInteruptable) {
        return;
    }
    debugSPIPrintInt("Unhandled Interrupt 15\n");
}

void IntHandlerException0C(void) {
    debugSPIPrint(DEBUG_EXCEPTIONS, "CPU Exc: Divide by Zero\n");
}
void IntHandlerException1C(void) {
    debugSPIPrint(DEBUG_EXCEPTIONS, "CPU Exc: Single Step\n");
    while (1)
        ;
}

void IntHandlerException2C(void) {
    debugSPIPrint(DEBUG_EXCEPTIONS, "CPU Exc: NMI\n");
    while (1)
        ;
}
void IntHandlerException3C(void) {
    debugSPIPrint(DEBUG_EXCEPTIONS, "CPU Exc: Breakpoint\n");
    while (1)
        ;
}
void IntHandlerException4C(void) {
    debugSPIPrint(DEBUG_EXCEPTIONS, "CPU Exc: Overflow Trap\n");
    while (1)
        ;
}
void IntHandlerException5C(void) {
    debugSPIPrint(DEBUG_EXCEPTIONS, "CPU Exc: BOUND exceeded\n");
    while (1)
        ;
}
void IntHandlerException6C(void) {
    uint32_t dwEbp = 0;
    debugSPIPrint(DEBUG_EXCEPTIONS, "CPU Exc: Invalid Opcode\n");
    __asm__ __volatile__(" mov %%esp, %%eax\n " : "=a"(dwEbp));
    debugSPIPrint(DEBUG_EXCEPTIONS, "   %08lX:%08lX\n", *((volatile uint32_t *)(dwEbp + 0x48)), *((volatile uint32_t *)(dwEbp + 0x44)));
    while (1)
        ;
}

void IntHandlerException7C(void) {
    debugSPIPrint(DEBUG_EXCEPTIONS, "CPU Exc: Coprocessor Absent\n");
}
void IntHandlerException8C(void) {
    debugSPIPrint(DEBUG_EXCEPTIONS, "CPU Exc: Double Fault\n");
    while (1)
        ;
}
void IntHandlerException9C(void) {
    debugSPIPrint(DEBUG_EXCEPTIONS, "CPU Exc: Copro Seg Overrun\n");
}
void IntHandlerExceptionAC(void) {
    debugSPIPrint(DEBUG_EXCEPTIONS, "CPU Exc: Invalid TSS\n");
    while (1)
        ;
}
void IntHandlerExceptionBC(void) {
    debugSPIPrint(DEBUG_EXCEPTIONS, "CPU Exc: Segment not present\n");
    while (1)
        ;
}
void IntHandlerExceptionCC(void) {
    debugSPIPrint(DEBUG_EXCEPTIONS, "CPU Exc: Stack Exception\n");
    while (1)
        ;
}
void IntHandlerExceptionDC(void) {
    debugSPIPrint(DEBUG_EXCEPTIONS, "CPU Exc: General Protection Fault\n");
    while (1)
        ;
}
void IntHandlerExceptionEC(void) {
    debugSPIPrint(DEBUG_EXCEPTIONS, "CPU Exc: Page Fault\n");
    while (1)
        ;
}
void IntHandlerExceptionFC(void) {
    debugSPIPrint(DEBUG_EXCEPTIONS, "CPU Exc: Reserved\n");
    while (1)
        ;
}
void IntHandlerException10C(void) {
    debugSPIPrint(DEBUG_EXCEPTIONS, "CPU Exc: Copro Error\n");
}
