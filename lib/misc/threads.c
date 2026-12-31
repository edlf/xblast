// SPDX-License-Identifier: GPL-2.0-or-later

#include "threads.h"
#include <stddef.h>

static Thread*                            currentThread;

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

void startThread(Thread* thread, void (*function)(void), uint8_t* stack, uint32_t stackSize) {
    // What switchStack() expects: 4 registers and where it returns to. Then where runFunction() would return to.
    uint32_t* top      = (uint32_t*)(stack + stackSize) - 6;

    top[4]             = (uint32_t)runFunction;
    top[5]             = 0;
    thread->otherStack = top;
    thread->function   = function;
    thread->isRunning  = false;
    thread->hasEnded   = false;
}

void runThread(Thread* thread) {
    Thread* const previous = currentThread;

    if (thread == NULL || thread->isRunning || thread->hasEnded) {
        return;
    }
    thread->isRunning = true;
    currentThread     = thread;
    switchStack(&thread->otherStack);
    currentThread     = previous;
    thread->isRunning = false;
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
