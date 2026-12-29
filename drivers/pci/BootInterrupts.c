// SPDX-License-Identifier: GPL-2.0-or-later

#include "BootInterrupts.h"
#include "BootVideo.h"
#include "cpu.h"
#include "drivers/usb/sys/BootUSB.h"
#include "i2c.h"
#include "ioports.h"
#include "lib/time/timeManagement.h"
#include "memory_layout.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/modchip/BootLPCMod.h"

#define EXCEPTION_COUNT 20
#define IRQ_COUNT       16

#define IRQ_TIMER 0
#define IRQ_USB1  1 // The controller at 0xfed00000
#define IRQ_VSYNC 3
#define IRQ_USB2  9 // The controller at 0xfed08000
#define IRQ_SMC   12
#define IRQ_IDE   14

// The first 8 IRQs come from the master interrupt controller, the others from the slave. It's connected to IRQ 2.
#define PIC1_COMMAND 0x20
#define PIC1_DATA    0x21
#define PIC2_COMMAND 0xa0
#define PIC2_DATA    0xa1
#define SLAVE_IRQ    2

// Where they are in the table of the CPU, after the exceptions
#define PIC1_FIRST_VECTOR 0x20
#define PIC2_FIRST_VECTOR 0x70

#define PIC_END_OF_INTERRUPT     0x20
#define PIC_END_OF_INTERRUPT_IRQ 0x60 // Plus the number of one of its 8 IRQs

typedef struct {
    uint16_t addressLow;
    uint16_t selector;
    uint16_t type;
    uint16_t addressHigh;
} IdtEntry;

// What InterruptStubs.S and the CPU leave on the stack
typedef struct {
    uint32_t number;
    uint32_t errorCode;
    uint32_t address; // Of the instruction
    uint32_t selector;
    uint32_t flags;
} ExceptionFrame;

// In InterruptStubs.S. They call the handlers below.
extern void (*const exceptionStubs[EXCEPTION_COUNT])(void);
extern void (*const interruptStubs[IRQ_COUNT])(void);
extern void         ignoredInterruptStub(void);

volatile TRAY_STATE trayState;
volatile bool       isPowerButtonPressed;
volatile bool       isHardwareReady;

static void         setVector(int vector, void (*stub)(void)) {
    volatile IdtEntry* entry = (volatile IdtEntry*)IDT_LOC + vector;

    entry->addressLow        = (uint32_t)stub;
    entry->selector          = 0x10;
    entry->type              = 0x8e00; // Interrupt gate, 32-bit
    entry->addressHigh       = (uint32_t)stub >> 16;
}

static void setupInterruptControllers(void) {
    IoOutputByte(PIC1_COMMAND, 0x15);
    IoOutputByte(PIC1_DATA, PIC1_FIRST_VECTOR);
    IoOutputByte(PIC1_DATA, 1 << SLAVE_IRQ);
    IoOutputByte(PIC1_DATA, 0x01); // x86 mode, normal end of interrupt
    IoOutputByte(PIC1_DATA, 0x00); // Enable all

    IoOutputByte(PIC2_COMMAND, 0x15);
    IoOutputByte(PIC2_DATA, PIC2_FIRST_VECTOR);
    IoOutputByte(PIC2_DATA, SLAVE_IRQ);
    IoOutputByte(PIC2_DATA, 0x01);                  // x86 mode, normal end of interrupt
    IoOutputByte(PIC2_DATA, isXBE() ? 0xaf : 0x00); // Enable all, or only the SMC and IDE
}

void BootInterruptsWriteIdt(void) {
    BIOS_TICK_COUNT = 0;
    trayState       = TRAY_NO_EVENT;

    for (int i = 0; i < 256; i++) {
        setVector(i, ignoredInterruptStub);
    }
    for (int i = 0; i < EXCEPTION_COUNT; i++) {
        setVector(i, exceptionStubs[i]);
    }
    for (int i = 0; i < IRQ_COUNT; i++) {
        setVector(i < 8 ? PIC1_FIRST_VECTOR + i : PIC2_FIRST_VECTOR + i - 8, interruptStubs[i]);
    }

    setupInterruptControllers();
    intel_interrupts_on();
}

static void updateAVMode(void) {
    const uint8_t mode = smcRead(SMC_REG_AV_PACK);

    if (VIDEO_AV_MODE != mode) {
        VIDEO_AV_MODE = 0xff;
        wait_ms_blocking(30);
        VIDEO_AV_MODE = mode;
        initVideo();
        wait_ms_blocking(200);
        initVideo();
    }
}

static void handleSmcEvents(void) {
    uint8_t events;

    if (smcTryRead(SMC_REG_INTERRUPT_REASON, &events) == false) {
        return;
    }
    debugSPIPrintInt("SMC events: 0x%02X\n", events);

    if (events & SMC_EVENT_POWER_BUTTON) {
        // The main loop does the rest, the drive could be in the middle of a command now
        smcWrite(SMC_REG_RESPONSE, SMC_RESPONSE_POWER_BUTTON_SEEN);
        isPowerButtonPressed = true;
    }
    if (events & SMC_EVENT_TRAY_CLOSED) {
        trayState = TRAY_CLOSED;
    }
    if (events & SMC_EVENT_TRAY_OPENING) {
        trayState = TRAY_OPEN_OR_OPENING;
        smcWrite(SMC_REG_RESPONSE, SMC_RESPONSE_TRAY_SEEN);
    }
    if (events & SMC_EVENT_AV_CABLE_CONNECTED) {
        updateAVMode();
    }
    if (events & SMC_EVENT_AV_CABLE_REMOVED) {
        VIDEO_AV_MODE = 0xff;
    }
    if (events & SMC_EVENT_EJECT_BUTTON) {
        trayState = TRAY_OPEN_OR_OPENING;
        smcWrite(SMC_REG_RESPONSE, SMC_RESPONSE_TRAY_SEEN);
        smcWrite(SMC_REG_TRAY, SMC_TRAY_EJECT);
    } else if (events & SMC_EVENT_TRAY_CLOSING) { // Not with the button, it opens again
        trayState = TRAY_CLOSING;
    }
}

static void endInterrupt(const uint32_t irq) {
    if (irq < 8) {
        IoOutputByte(PIC1_COMMAND, PIC_END_OF_INTERRUPT);
    } else {
        IoOutputByte(PIC2_COMMAND, PIC_END_OF_INTERRUPT_IRQ + irq - 8);
        IoOutputByte(PIC1_COMMAND, PIC_END_OF_INTERRUPT_IRQ + SLAVE_IRQ);
    }
}

void handleInterrupt(const uint32_t irq) {
    switch (irq) {
    case IRQ_TIMER: // 1000.15 Hz
        BIOS_TICK_COUNT++;
        updateTime();
        break;

    case IRQ_USB1:
    case IRQ_USB2:
        if (isHardwareReady) {
            USBGetEvents();
        }
        break;

    case IRQ_VSYNC:
        *(volatile uint32_t*)0xfd600100 = 1; // Seen
        break;

    case IRQ_SMC:
        // Writing back the bits that are set clears them
        IoOutputWord(0x8000, IoInputWord(0x8000));
        handleSmcEvents();
        IoOutputWord(0x8020, IoInputWord(0x8020) | 0x0200); // The EXTSMI# pin
        break;

    case IRQ_IDE:
        if (isHardwareReady) {
            IoInputByte(0x1f7); // Reading the status is enough, transfers are polled
        }
        break;

    default: // The I2C controller too, its transfers are polled
        debugSPIPrintInt("Nothing to do for IRQ %u\n", irq);
        break;
    }
    endInterrupt(irq);
}

void handleException(const ExceptionFrame* frame) {
    static const char* const names[EXCEPTION_COUNT] __attribute__((unused)) = {
        "Divide by zero",
        "Single step",
        "NMI",
        "Breakpoint",
        "Overflow trap",
        "BOUND exceeded",
        "Invalid opcode",
        "Coprocessor absent",
        "Double fault",
        "Coprocessor segment overrun",
        "Invalid TSS",
        "Segment not present",
        "Stack exception",
        "General protection fault",
        "Page fault",
        "Reserved",
        "Coprocessor error",
        "Alignment check",
        "Machine check",
        "SSE error",
    };

    debugSPIPrint(DEBUG_EXCEPTIONS, "CPU exception: %s, error code 0x%X, at %02X:%08X\n", names[frame->number], frame->errorCode, frame->selector, frame->address);
    while (1)
        ;
}
