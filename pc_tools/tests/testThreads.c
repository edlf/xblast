// SPDX-License-Identifier: GPL-2.0-or-later

#include "BootInterrupts.h"
#include "WebServerOps.h"
#include "drivers/usb/sys/BootUSB.h"
#include "drivers/video/ScreenSaver.h"
#include "fakes.h"
#include "i2c.h"
#include "ioports.h"
#include "lib/misc/backgroundTasks.h"
#include "lib/misc/threads.h"
#include "lib/time/timeManagement.h"
#include "string.h"
#include "tests.h"
#include "xblast/modchip/LCDRingBuffer.h"

#define THREAD_COUNT 3

static uint8_t      stacks[THREAD_COUNT][THREAD_STACK_SIZE] __attribute__((aligned(16)));
static Thread       threads[THREAD_COUNT];
static char         order[100]; // What ran, a letter for each step
static uint32_t     mainLoopCount;
static NetworkState networkState;

static void         addStep(char step) {
    const uint32_t length = strlen(order);

    if (length < sizeof(order) - 1) {
        order[length]     = step;
        order[length + 1] = '\0';
    }
}

static bool isOrder(const char* expected) {
    const bool result = strcmp(order, expected) == 0;

    if (result == false) {
        print("    order: %s\n", order);
    }
    order[0] = '\0';
    return result;
}

static void start(int thread, void (*function)(void)) {
    startThread(&threads[thread], "Test", function, stacks[thread], THREAD_STACK_SIZE);
}

// The main loop, with only threads[0] in it. A ms passes each time.
static void pollFakeUSB(void) {
    CHECK(getCurrentThread() == NULL);
    mainLoopCount++;
    msCount++;
    runThread(&threads[0]);
}

static void doNothing(void) {
}

// The makefile hides everything defined here from the other tests
#define smcPowerOffIfRequested doNothing
#define currentNetworkState    networkState
#define run_lwip               doNothing
#define updateLCDRingBuffer    doNothing
#define updateScreenSaver      doNothing
#define USBPoll                pollFakeUSB
#define runBackgroundTasks     testedRunBackgroundTasks
#define IoInputDword(port)     0
#include "lib/misc/backgroundTasks.c"
#include "lib/time/timeManagement.c"

static void runTwoSteps(void) {
    CHECK(getCurrentThread() == &threads[0]);
    addStep('a');
    yieldThread();
    CHECK(getCurrentThread() == &threads[0]);
    addStep('b');
}

static void testSwitching(void) {
    startTest("Threads: switching");
    CHECK(getCurrentThread() == NULL);
    yieldThread(); // Nowhere to go
    runThread(NULL);

    start(0, runTwoSteps);
    CHECK(isOrder(""));
    runThread(&threads[0]);
    CHECK(getCurrentThread() == NULL && threads[0].hasEnded == false && threads[0].isRunning == false);
    addStep('-');
    runThread(&threads[0]);
    CHECK(threads[0].hasEnded && threads[0].isRunning == false);
    runThread(&threads[0]); // It doesn't start again
    CHECK(isOrder("a-b"));

    start(0, runTwoSteps);
    runThread(&threads[0]);
    start(0, runTwoSteps); // Forgets what it was doing
    runThread(&threads[0]);
    runThread(&threads[0]);
    CHECK(isOrder("aab"));
}

static void runInner(void) {
    CHECK(getCurrentThread() == &threads[1]);
    addStep('c');
    runThread(&threads[0]); // Waits for this one
    runThread(&threads[1]);
    yieldThread();
    addStep('d');
}

static void runOuter(void) {
    addStep('a');
    runThread(&threads[1]);
    CHECK(getCurrentThread() == &threads[0]);
    addStep('b');
    yieldThread(); // To the main loop, not to the other thread
    addStep('e');
}

static void testNesting(void) {
    startTest("Threads: one runs another one");
    start(0, runOuter);
    start(1, runInner);
    runThread(&threads[0]);
    addStep('-');
    runThread(&threads[1]); // Something else can go on with it
    runThread(&threads[0]);
    CHECK(isOrder("acb-de") && threads[0].hasEnded && threads[1].hasEnded);
}

// Different values in as many registers and variables as possible, that have to be the same after each switch
static uint32_t calculate(uint32_t seed, bool mustYield) {
    uint32_t values[16], sum = seed;
    double   fraction = seed;

    for (uint32_t i = 0; i < 16; i++) {
        values[i] = seed * (i + 1);
    }
    for (uint32_t i = 0; i < 1000; i++) {
        const uint32_t a = values[i % 16], b = values[(i + 5) % 16], c = sum ^ i, d = sum * 3;

        if (mustYield) {
            yieldThread();
        }
        sum            = sum * 31 + a + (b ^ c) + d;
        values[i % 16] = sum;
        fraction       = fraction * 0.5 + (sum & 0xff);
    }
    return sum + (uint32_t)fraction;
}

static uint32_t results[THREAD_COUNT];

static void     runCalculation(void) {
    const int thread = getCurrentThread() - threads;

    // The compiler expects that for SSE
    CHECK(((uint32_t)__builtin_frame_address(0) + 8) % 16 == 0);
    results[thread] = calculate(thread + 1, true);
}

static void testRegisters(void) {
    bool isOver = false;

    startTest("Threads: many switches");
    for (int i = 0; i < THREAD_COUNT; i++) {
        start(i, runCalculation);
    }
    while (isOver == false) {
        isOver = true;
        for (int i = 0; i < THREAD_COUNT; i++) {
            runThread(&threads[i]);
            isOver = isOver && threads[i].hasEnded;
        }
    }
    for (int i = 0; i < THREAD_COUNT; i++) {
        CHECK(results[i] == calculate(i + 1, false));
    }
}

static void runSleep(void) {
    const uint32_t startTime = msCount;

    addStep('a');
    wait_ms(20);
    CHECK(msCount - startTime == 20);
    addStep('b');
}

static void testSleep(void) {
    startTest("Threads: the main loop goes on while one waits");
    msCount       = 0;
    mainLoopCount = 0;
    start(0, runSleep);
    wait_ms(10);
    CHECK(mainLoopCount == 10 && isOrder("a"));
    wait_ms(40);
    CHECK(mainLoopCount == 50 && isOrder("b") && threads[0].hasEnded);
    msCount = 0;
}

static Lock lock, otherLock;

static void runWithLock(void) {
    takeLock(&lock);
    addStep('a');
    yieldThread();
    yieldThread();
    addStep('b');
    releaseLock(&lock);
    yieldThread();
    addStep('c');
}

static void runWaiting(void) {
    addStep('1');
    takeLock(&lock);
    addStep('2');
    releaseLock(&lock);
}

static void testLocks(void) {
    startTest("Threads: locks");
    takeLock(&lock);
    releaseLock(&lock);

    // The main loop needs it
    start(0, runWithLock);
    runThread(&threads[0]);
    takeLock(&lock);
    CHECK(lock.count == 1 && lock.owner == NULL && isOrder("ab"));
    // It has it now
    start(1, runWaiting);
    runThread(&threads[1]);
    runThread(&threads[1]);
    CHECK(isOrder("1") && threads[1].hasEnded == false);
    releaseLock(&lock);
    runThread(&threads[1]);
    CHECK(isOrder("2") && threads[1].hasEnded && lock.count == 0);

    // Another thread needs it. The main loop goes on in the meantime.
    start(0, runWithLock);
    start(1, runWaiting);
    runThread(&threads[0]);
    for (int i = 0; i < 10 && threads[1].hasEnded == false; i++) {
        runThread(&threads[1]);
        addStep('-');
    }
    CHECK(isOrder("a1-b-2-") && threads[1].hasEnded && lock.count == 0);
}

static int holdTwice(int depth) {
    HOLD_LOCK(&lock);
    CHECK(lock.count == 3 - depth && lock.owner == getCurrentThread());
    yieldThread();
    if (depth > 0) {
        return holdTwice(depth - 1);
    }
    return 5;
}

static void runHolding(void) {
    CHECK(holdTwice(2) == 5 && lock.count == 0);
    addStep('a');
}

static void testNestedLocks(void) {
    startTest("Threads: taking a lock again");
    CHECK(holdTwice(2) == 5 && lock.count == 0);

    // The others wait until the last release
    start(0, runHolding);
    start(1, runWaiting);
    runThread(&threads[0]);
    runThread(&threads[1]);
    takeLock(&lock);
    addStep('-');
    releaseLock(&lock);
    while (threads[0].hasEnded == false || threads[1].hasEnded == false) {
        runThread(&threads[0]);
        runThread(&threads[1]);
    }
    CHECK(isOrder("1a-2") && lock.count == 0);
}

// Uses that much, but only writes to the start and the end of it
static void __attribute__((noinline)) useStack(uint32_t size) {
    volatile uint8_t data[size];

    data[0]        = 1;
    data[size - 1] = 1;
    yieldThread();
    CHECK(data[0] == 1 && data[size - 1] == 1);
}

static void useLittle(void) {
    yieldThread();
}

static void use100KB(void) {
    useStack(100 * 1024);
}

static uint32_t countThreads(const Thread* thread) {
    uint32_t count = 0;

    for (const Thread* other = getFirstThread(); other != NULL; other = other->next) {
        count += other == thread;
    }
    return count;
}

static void testFreeStack(void) {
    static uint8_t stack[THREAD_STACK_SIZE] __attribute__((aligned(16)));
    static Thread  thread;
    uint32_t       free;

    startTest("Threads: free stack");
    CHECK(countThreads(&thread) == 0);
    startThread(&thread, "Little", useLittle, stack, sizeof(stack));
    CHECK(countThreads(&thread) == 1 && getFirstThread() == &thread && strcmp(thread.name, "Little") == 0);
    CHECK(getFreeStack(&thread) >= sizeof(stack) - 32); // Only what startThread() puts there
    runThread(&thread);
    free = getFreeStack(&thread);
    CHECK(free < sizeof(stack) - 32 && free > sizeof(stack) - 10 * 1024);

    startThread(&thread, "100KB", use100KB, stack, sizeof(stack));
    runThread(&thread);
    free = getFreeStack(&thread);
    CHECK(free <= sizeof(stack) - 100 * 1024 && free > sizeof(stack) - 110 * 1024);
    runThread(&thread);
    CHECK(thread.hasEnded && getFreeStack(&thread) <= free);
    free = getFreeStack(&thread);

    // The least it ever had, also of the last time
    startThread(&thread, "Little", useLittle, stack, sizeof(stack));
    runThread(&thread);
    CHECK(getFreeStack(&thread) == free && countThreads(&thread) == 1 && errorsShown == 0);
}

static uint8_t* overflowStack;

static void     damageEnd(void) {
    overflowStack[4] = 0;
    yieldThread();
}

static void testStackOverflow(void) {
    static uint8_t memory[THREAD_STACK_SIZE] __attribute__((aligned(16))); // The stack is only the end of it
    static Thread  thread;
    const uint32_t size = 64 * 1024;

    startTest("Threads: stops when a stack is too small");
    overflowStack = &memory[sizeof(memory) - size];
    startThread(&thread, "Fits", useLittle, overflowStack, size);
    runThread(&thread);
    runThread(&thread);
    CHECK(thread.hasEnded && errorsShown == 0);

    startThread(&thread, "Damaged", damageEnd, overflowStack, size);
    CHECK(errorsShown == 0);
    runThread(&thread);
    CHECK(errorsShown == 1 && strcmp(lastError, "The thread \"Damaged\" needs more stack.") == 0);

    // Goes past the end without writing anything there
    startThread(&thread, "Too big", use100KB, overflowStack, size);
    runThread(&thread);
    CHECK(errorsShown == 2 && strcmp(lastError, "The thread \"Too big\" needs more stack.") == 0);
    CHECK(getCurrentThread() == NULL);
    startThread(&thread, "Unused", useLittle, overflowStack, size);
    errorsShown = 0;
}

static void runWithBoth(void) {
    takeLock(&otherLock);
    addStep('1');
    takeLock(&lock);
    addStep('2');
    releaseLock(&lock);
    releaseLock(&otherLock);
}

// The main loop waits for a thread that waits for another one, which nothing else runs
static void testLockChain(void) {
    startTest("Threads: waiting for one that waits");
    start(0, runWithLock);
    start(1, runWithBoth);
    runThread(&threads[0]);
    runThread(&threads[1]);
    takeLock(&otherLock);
    CHECK(isOrder("a1b2") && threads[1].hasEnded);
    releaseLock(&otherLock);
}

void testThreads(void) {
    testSwitching();
    testNesting();
    testRegisters();
    testSleep();
    testLocks();
    testNestedLocks();
    testFreeStack();
    testStackOverflow();
    testLockChain();
}
