// SPDX-License-Identifier: GPL-2.0-or-later

#include "tests.h"
#include "fakes.h"
#include "host.h"
#include "string.h"

int             vsprintf(char* buf, const char* fmt, va_list args);

static uint32_t testCount, checkCount, failureCount;

void            print(const char* format, ...) {
    static char text[8192];
    va_list     args;

    va_start(args, format);
    vsprintf(text, format, args);
    va_end(args);
    hostPrint(text);
}

void startTest(const char* name) {
    testCount++;
    print("%s\n", name);
}

static void printEnd(const char* title, const char* text) {
    const uint32_t length = strlen(text);

    if (length != 0) {
        print("    %s: %s\n", title, &text[length > 400 ? length - 400 : 0]);
    }
}

void check(bool success, const char* what, const char* file, int line) {
    static int lastLine;

    checkCount++;
    if (success) {
        return;
    }
    failureCount++;
    if (line == lastLine) {
        return; // Same check for something else, once is enough
    }
    lastLine = line;
    print("  FAILED %s:%d: %s\n", file, line, what);
    printEnd("screen", screen);
    printEnd("menus", menusShown);
}

int main(void) {
    testBus();
    testInterruptStubs();
    testCrypto();
    testEeprom();
    testSettings();
    testFatx();
    testFiles();
    testDiscBrowser();
    testScripts();
    testSpi();
    testSerialPort();
    testFlash();
    testFtp();
    testUpload();
    testAddress();
    testHeap();
    testIde();
    testIso();
    testKeyboard();
    testLcd();
    testLoader();
    testMenus();
    testModchip();
    testNetwork();
    testNumbers();
    testRamTest();
    testThreads();
    testTime();
    testUnpack();
    testUsb();
    testUsbKeyboard();
    testUsbStorage();
    testWebServer();
    testXenium();
    testModxo();
    testIconMenu();
    testVideo();

    print("\n%u tests, %u checks, %u failed\n", testCount, checkCount, failureCount);
    return failureCount != 0;
}
