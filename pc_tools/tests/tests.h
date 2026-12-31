// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef TESTS_TESTS_H_
#define TESTS_TESTS_H_

#include <stdbool.h>
#include <stdint.h>

// The test goes on after a failure
#define CHECK(condition) check((condition), #condition, __FILE__, __LINE__)

void     startTest(const char* name);
void     check(bool success, const char* what, const char* file, int line);
void     print(const char* format, ...);

bool     isDriveValid(bool allowLostSpace); // E:, from testFatx.c
uint64_t countFreeSpace(char letter);       // Of the hard drive, in bytes

// usb0, from testUsbStorage.c
typedef enum { USB_FAT12,
               USB_FAT16,
               USB_FAT32,
               USB_EXFAT,
               USB_FATX, // Memory unit
               USB_EMPTY } UsbFormat;

void            plugUsbDrive(UsbFormat format);
void            replugUsbDrive(void); // The same one, with what's on it
void            unplugUsbDrive(void);
void            failUsbDrive(uint32_t transfers); // Stops answering after that many
bool            isUsbDriveValid(bool allowLostSpace);
uint64_t        countUsbFreeSpace(UsbFormat format);
void            addUsbFile(const char* name, uint32_t size); // To the root. Without its content.

extern uint32_t currentTime; // Of lwIP, in ms. From testFtp.c.

void            testAddress(void);
void            testBus(void);
void            testCrypto(void);
void            testDiscBrowser(void);
void            testEeprom(void);
void            testFatx(void);
void            testFiles(void);
void            testFlash(void);
void            testFtp(void);
void            testUpload(void);
void            testHeap(void);
void            testIconMenu(void);
void            testIde(void);
void            testInterruptStubs(void);
void            testIso(void);
void            testKeyboard(void);
void            testLcd(void);
void            testLoader(void);
void            testMenus(void);
void            testModchip(void);
void            testNetwork(void);
void            testNumbers(void);
void            testRamTest(void);
void            testScripts(void);
void            testSerialPort(void);
void            testSettings(void);
void            testSpi(void);
void            testThreads(void);
void            testTime(void);
void            testUnpack(void);
void            testUsb(void);
void            testUsbKeyboard(void);
void            testUsbStorage(void);
void            testVideo(void);
void            testWebServer(void);
void            testModxo(void);
void            testXenium(void);

#endif /* TESTS_TESTS_H_ */
