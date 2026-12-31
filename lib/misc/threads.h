// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * Threads for work that has to wait in the middle of something, while the menus go on. Each has its own stack. They only
 * switch where they call yieldThread(), runBackgroundTasks(), wait_ms() or takeLock(): nothing else changes in between, except
 * for what interrupts do. Interrupt handlers can't use anything of this.
 *
 * There's no list of threads. Something in runBackgroundTasks() has to call runThread(), like USBPoll() does for USB.
 */

#ifndef LIB_MISC_THREADS_H_
#define LIB_MISC_THREADS_H_

#include <stdbool.h>
#include <stdint.h>

// Interrupts use the stack of the thread too
#ifndef THREAD_STACK_SIZE
#define THREAD_STACK_SIZE (16 * 1024)
#endif

typedef struct Thread {
    const char* name;
    uint32_t*   otherStack; // Of the thread while it waits, or of what called runThread() while it runs
    uint32_t*   stackEnd;   // It grows down to there
    uint32_t    stackSize;
    uint32_t    lastStackUse; // Before it was started again
    void (*function)(void);
    bool           isRunning;
    bool           hasEnded; // The function returned
    struct Thread* next;     // In the list of getFirstThread()
} Thread;

// The stack has to be aligned to 16 bytes, and its size too. The function doesn't run before runThread(). Thread and stack
// can be used again, but never be freed.
void          startThread(Thread* thread, const char* name, void (*function)(void), uint8_t* stack, uint32_t stackSize);

// Until it yields or ends. Does nothing if it already runs or has ended. If it used more than its stack, something else in
// memory was overwritten: XBlast OS stops there, with a message. If something is being flashed, once that's done.
void          runThread(Thread* thread);

// Goes back to what called runThread(), which goes on from here the next time. Does nothing outside of a thread.
void          yieldThread(void);

// NULL outside of a thread
Thread*       getCurrentThread(void);

// Every one that was ever started, or NULL
const Thread* getFirstThread(void);

// In bytes, at the time it had the least
uint32_t      getFreeStack(const Thread* thread);

// For what only one thread can use at a time, even if it yields in the meantime. Starts as {0}.
typedef struct {
    uint32_t count; // How many times the owner took it, 0 if it's free
    Thread*  owner; // NULL outside of a thread
} Lock;

// Runs the owner until it releases the lock. The owner can take it again, and has to release it as many times. Not for the
// USB thread: only USBPoll() can run it.
// A thread that takes it again and again has to yield in between, or what waits for it never gets a turn.
void takeLock(Lock* lock);
void releaseLock(Lock* lock);

// Takes it until the end of the block, also when that's left with return
#define HOLD_LOCK(lock) Lock* const heldLock __attribute__((cleanup(releaseHeldLock))) = takeLockToHold(lock)

static inline Lock* takeLockToHold(Lock* lock) {
    takeLock(lock);
    return lock;
}

static inline void releaseHeldLock(Lock* const* lock) {
    releaseLock(*lock);
}

#endif /* LIB_MISC_THREADS_H_ */
