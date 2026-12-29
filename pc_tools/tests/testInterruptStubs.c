// SPDX-License-Identifier: GPL-2.0-or-later

#include "string.h"
#include "tests.h"
#include <stdint.h>

// Runs drivers/pci/InterruptStubs.S on this computer. The code below does what the CPU does for an interrupt: it pushes
// the flags, the code segment and the address, then jumps to the stub.

typedef struct {
    uint32_t number, errorCode, address, selector, flags;
} ExceptionFrame;

extern void (*const interruptStubs[16])(void);
extern void (*const exceptionStubs[20])(void);
extern void           ignoredInterruptStub(void);

static int            calledIrq, callCount;
static uint32_t       flagsInHandler, stackInHandler;
static ExceptionFrame exception;
static void*          afterException[5];

#define FLAG_DIRECTION 0x400
#define FLAG_CARRY     0x001

static uint32_t getFlags(void) {
    uint32_t flags;

    __asm__ __volatile__("pushf\npop %0\n" : "=r"(flags));
    return flags;
}

// Called by the stubs. A handler can change any FPU and SSE register.
void handleInterrupt(uint32_t irq) {
    flagsInHandler = getFlags();
    stackInHandler = (uint32_t)&irq; // Where the argument is
    calledIrq      = irq;
    callCount++;
    __asm__ __volatile__("fninit\nfldz\nfldz\nxorps %%xmm3, %%xmm3\nstc\n" : : : "xmm3");
}

void handleException(const ExceptionFrame* frame) {
    flagsInHandler = getFlags();
    stackInHandler = (uint32_t)&frame;
    memcpy(&exception, frame, sizeof(exception));
    __asm__ __volatile__("cld");
    __builtin_longjmp(afterException, 1);
}

// Registers in the order of pusha: edi, esi, ebp, esp, ebx, edx, ecx, eax, then the flags
void runInterruptStub(void (*stub)(void), uint32_t stackOffset, const uint32_t* before, uint32_t* after, float* sse, double* fpu);
__asm__(
    ".text\n"
    "runInterruptStub:\n"
    "pusha\n"
    "mov 36(%esp), %eax\n"
    "mov %eax, stubToRun\n"
    "mov 48(%esp), %eax\n"
    "mov %eax, registersAfter\n"
    "mov 52(%esp), %eax\n"
    "movups (%eax), %xmm3\n"
    "mov 56(%esp), %eax\n"
    "fldl (%eax)\n"
    "mov 44(%esp), %eax\n"
    "mov %esp, savedStack\n"
    "sub 40(%esp), %esp\n"
    "mov %esp, stackBefore\n"
    "pushl 32(%eax)\n"
    "popf\n"
    "pushl 32(%eax)\n"
    "mov (%eax), %edi\n"
    "mov 4(%eax), %esi\n"
    "mov 8(%eax), %ebp\n"
    "mov 16(%eax), %ebx\n"
    "mov 20(%eax), %edx\n"
    "mov 24(%eax), %ecx\n"
    "mov 28(%eax), %eax\n"
    "push %cs\n"
    "push $returnedFromStub\n"
    "jmp *stubToRun\n"
    "returnedFromStub:\n"
    "pushf\n"
    "pusha\n"
    "cld\n"
    "mov registersAfter, %edi\n"
    "mov %esp, %esi\n"
    "mov $9, %ecx\n"
    "rep movsl\n"
    "mov savedStack, %esp\n"
    "mov 52(%esp), %eax\n"
    "movups %xmm3, (%eax)\n"
    "mov 56(%esp), %eax\n"
    "fstpl (%eax)\n"
    "popa\n"
    "ret\n"
    ".globl runExceptionStub\n"
    "runExceptionStub:\n" // stub, stack offset, has an error code, error code
    "mov 4(%esp), %eax\n"
    "mov 12(%esp), %ecx\n"
    "mov 16(%esp), %edx\n"
    "sub 8(%esp), %esp\n"
    "pushl $0x12345678\n"
    "pushl $0x10\n"
    "pushl $0x89ABCDEF\n"
    "test %ecx, %ecx\n"
    "jz 1f\n"
    "push %edx\n"
    "1: std\n"
    "jmp *%eax\n"
    ".local stubToRun, registersAfter, savedStack, stackBefore\n"
    ".comm stubToRun, 4\n"
    ".comm registersAfter, 4\n"
    ".comm savedStack, 4\n"
    ".comm stackBefore, 4\n");
extern void                           runExceptionStub(void (*stub)(void), uint32_t stackOffset, uint32_t hasErrorCode, uint32_t errorCode);

static void __attribute__((noinline)) testInterruptStub(void (*stub)(void), uint32_t stackOffset, uint32_t flags) {
    const uint32_t before[9] = {0x11111111, 0x22222222, 0x33333333, 0, 0x55555555, 0x66666666, 0x77777777, 0x88888888, (getFlags() & ~(FLAG_DIRECTION | FLAG_CARRY)) | flags};
    uint32_t       after[9];
    float          sse[4] = {1.5f, -2, 3, 4};
    double         fpu    = 0.1;

    runInterruptStub(stub, stackOffset, before, after, sse, &fpu);
    CHECK(memcmp(before, after, 3 * 4) == 0 && memcmp(&before[4], &after[4], 4 * 4) == 0);
    CHECK((after[8] & (FLAG_DIRECTION | FLAG_CARRY)) == flags);
    CHECK(sse[0] == 1.5f && sse[1] == -2 && sse[2] == 3 && sse[3] == 4 && fpu == 0.1);
}

static void testException(int number, uint32_t stackOffset) {
    const bool hasErrorCode = number == 8 || (number >= 10 && number <= 14) || number == 17;

    memset(&exception, 0xff, sizeof(exception));
    if (__builtin_setjmp(afterException) == 0) {
        runExceptionStub(exceptionStubs[number], stackOffset, hasErrorCode, 0x5A00 + number);
    }
    CHECK(exception.number == number && exception.errorCode == (hasErrorCode ? 0x5A00 + number : 0));
    CHECK(exception.address == 0x89ABCDEF && exception.selector == 0x10 && exception.flags == 0x12345678);
    CHECK((flagsInHandler & FLAG_DIRECTION) == 0 && stackInHandler % 16 == 0);
}

void testInterruptStubs(void) {
    startTest("Interrupts: the interrupted code doesn't notice them");
    for (uint32_t i = 0; i < 17 * 4 * 4; i++) {
        const uint32_t irq         = i / 16;
        const uint32_t stackOffset = i % 4 * 4;
        const uint32_t flags       = (i & 4 ? FLAG_DIRECTION : 0) | (i & 8 ? FLAG_CARRY : 0);

        calledIrq                  = -1;
        callCount                  = 0;
        testInterruptStub(irq < 16 ? interruptStubs[irq] : ignoredInterruptStub, stackOffset, flags);
        if (irq < 16) {
            CHECK(callCount == 1 && calledIrq == irq && (flagsInHandler & FLAG_DIRECTION) == 0 && stackInHandler % 16 == 0);
        } else {
            CHECK(callCount == 0);
        }
    }

    startTest("Interrupts: exceptions with and without an error code");
    for (int i = 0; i < 20 * 4; i++) {
        testException(i / 4, i % 4 * 4);
    }
}
