// SPDX-License-Identifier: GPL-2.0-or-later

#include "threads.h"
#include "FlashDriver.h"
#include "statusMessages.h"
#include <stddef.h>

#define UNUSED_STACK  0x57AC57AC // What's in a stack before it's used
#define MARKER_LENGTH 16         // Of these at the end have to stay. More than one: a function doesn't write to all of its stack.

// Some of it can still be marked as used by the last thread, the tests would complain
#define ANY_STACK __attribute__((no_sanitize("address")))

static Thread*                            currentThread;
static Thread*                            firstThread;
static const char*                        overflowedThread; // Its name, or NULL

// Continues on the other stack, and leaves this one there. noipa: the compiler must not expect anything to be the same after it.
static void __attribute__((naked, noipa)) switchStack(uint32_t** otherStack __attribute__((unused))) {
    // The registers that functions have to preserve, everything else is saved by the caller
    __asm__("movl 4(%esp), %eax\n"
            "pushl %ebp\n"
            "pushl %ebx\n"
            "pushl %esi\n"
            "pushl %edi\n"
            "xchgl %esp, (%eax)\n"
            "popl %edi\n"
            "popl %esi\n"
            "popl %ebx\n"
            "popl %ebp\n"
            "ret\n");
}

// The first thing on each stack
static void runFunction(void) {
    currentThread->function();
    currentThread->hasEnded = true;
    yieldThread(); // Never returns, runThread() doesn't run it anymore
}

static void ANY_STACK clearStack(volatile uint32_t* stack, uint32_t length) {
    for (uint32_t i = 0; i < length; i++) {
        stack[i] = UNUSED_STACK;
    }
}

static uint32_t ANY_STACK getStackUse(const Thread* thread) {
    const volatile uint32_t* const stack  = thread->stackEnd;
    const uint32_t                 length = thread->stackSize / 4;
    uint32_t                       unused = 0;

    while (unused < length && stack[unused] == UNUSED_STACK) {
        unused++;
    }

    const uint32_t use = (length - unused) * 4;
    return use > thread->lastStackUse ? use : thread->lastStackUse;
}

static bool ANY_STACK hasMarker(const volatile uint32_t* stackEnd) {
    for (uint32_t i = 0; i < MARKER_LENGTH; i++) {
        if (stackEnd[i] != UNUSED_STACK) {
            return false;
        }
    }
    return true;
}

static bool isInList(const Thread* thread) {
    for (const Thread* other = firstThread; other != NULL; other = other->next) {
        if (other == thread) {
            return true;
        }
    }
    return false;
}

const Thread* getFirstThread(void) {
    return firstThread;
}

uint32_t getFreeStack(const Thread* thread) {
    return thread->stackSize - getStackUse(thread);
}

void startThread(Thread* thread, const char* name, void (*function)(void), uint8_t* stack, uint32_t stackSize) {
    // What switchStack() expects: 4 registers and where it returns to. Then where runFunction() would return to.
    uint32_t* top = (uint32_t*)(stack + stackSize) - 6;

    if (isInList(thread)) {
        thread->lastStackUse = getStackUse(thread);
    } else {
        thread->lastStackUse = 0;
        thread->next         = firstThread;
        firstThread          = thread;
    }

    clearStack((uint32_t*)stack, stackSize / 4);
    top[4]             = (uint32_t)runFunction;
    top[5]             = 0;
    thread->name       = name;
    thread->otherStack = top;
    thread->stackEnd   = (uint32_t*)stack;
    thread->stackSize  = stackSize;
    thread->function   = function;
    thread->isRunning  = false;
    thread->hasEnded   = false;
}

// While flashing, it waits for the end of the job: the console may not start with half a BIOS
static void stopUnlessFlashing(void) {
    const char* const name   = overflowedThread;
    const char*       format = "The thread \"%s\" needs more stack.";

    switch (Flash_getProgress().currentFlashOp) {
    case FlashOp_Idle:
        break;
    case FlashOp_Completed:
        format = "The thread \"%s\" needs more stack.\n\nThe flash job was finished first, it's complete.";
        break;
    case FlashOp_Error:
        format = "The thread \"%s\" needs more stack.\n\nThe flash job failed!";
        break;
    default:
        return;
    }
    overflowedThread = NULL;
    stopWithError(format, name);
}

void runThread(Thread* thread) {
    Thread* const previous = currentThread;

    if (overflowedThread != NULL) {
        stopUnlessFlashing();
    }
    if (thread == NULL || thread->isRunning || thread->hasEnded) {
        return;
    }

    // From before: Thread could be what an overflow damages
    const char* const     name     = thread->name;
    const uint32_t* const stackEnd = thread->stackEnd;

    thread->isRunning              = true;
    currentThread                  = thread;
    switchStack(&thread->otherStack);
    currentThread     = previous;
    thread->isRunning = false;
    if (thread->otherStack < stackEnd + MARKER_LENGTH || hasMarker(stackEnd) == false) {
        thread->hasEnded = true; // Never runs again
        overflowedThread = name;
        stopUnlessFlashing();
    }
}

void yieldThread(void) {
    if (currentThread != NULL) {
        switchStack(&currentThread->otherStack);
    }
}

Thread* getCurrentThread(void) {
    return currentThread;
}

void takeLock(Lock* lock) {
    while (lock->count > 0 && lock->owner != currentThread) {
        runThread(lock->owner); // The main loop may be waiting for this thread, it can't run the owner then
        yieldThread();
    }
    lock->count++;
    lock->owner = currentThread;
}

void releaseLock(Lock* lock) {
    lock->count--;
}
