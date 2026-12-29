// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef TESTS_TESTS_H_
#define TESTS_TESTS_H_

#include <stdbool.h>

// The test goes on after a failure
#define CHECK(condition) check((condition), #condition, __FILE__, __LINE__)

void startTest(const char* name);
void check(bool success, const char* what, const char* file, int line);
void print(const char* format, ...);

bool isDriveValid(bool allowLostSpace); // E:, from testFatx.c

void testBus(void);
void testCrypto(void);
void testEeprom(void);
void testFatx(void);
void testFiles(void);
void testFlash(void);
void testFtp(void);
void testUpload(void);
void testIconMenu(void);
void testIde(void);
void testInterruptStubs(void);
void testKeyboard(void);
void testLcd(void);
void testLoader(void);
void testMenus(void);
void testNetwork(void);
void testNumbers(void);
void testScripts(void);
void testSettings(void);
void testUnpack(void);
void testUsb(void);
void testUsbKeyboard(void);
void testUsbStorage(void);
void testXenium(void);

#endif /* TESTS_TESTS_H_ */
