# SPDX-License-Identifier: GPL-2.0-or-later

# Runs parts of the firmware on the PC, against a fake Xbox. Use "make test" from the main folder.
# DEBUG=1 and the other options of the main Makefile are used here too.

# Remembers the headers each file uses. -MP: a deleted header isn't an error.
DEPEND := -MMD -MP

# A folder for each set of options
BUILD := $(TOPDIR)/output/obj/tests-$(shell echo '$(CFLAGS) $(DEPEND)' | cksum | cut -d' ' -f1)

TESTS := tests testAddress damage fakes fakeDrive fakeFlash fakeLcd flashImage testBus testCrypto testDiscBrowser testEeprom testFatx testFiles testFlash testFtp testHeap testIconMenu testIde testInterruptStubs testIso testKeyboard testLcd testLoader testMenus testModchip testModxo testNetwork testNumbers testRamTest testScripts testSerialPort testSettings testSpi testThreads testTime testUnpack testUpload testUsb testUsbKeyboard testUsbStorage testVideo testWebServer testXenium

# The code to test
FIRMWARE := \
	BootFAT FATFolder BootFATX Drive BootHddKey BootEEPROM rc4 sha1 md5 crc32 vsprintf print string sortHelpers strtol threads \
	FlashDriver FlashLowLevel OSImage FlashUi HardwareIdentifier PowerManagement xblastScriptEngine \
	xblastSettings xblastSettingsChangeTracker xblastSettingsDefs xblastSettingsImportExport \
	ModchipBanks Modxo PrometheOS UserBanks Xenium XeniumOS TextMenu ConfirmDialog ScrollBar DumpFile FileBrowser FileExplorer FileOperations USBDrives usbstorage \
	BankSelectMenuInit DeveloperMenuInit EepromEditMenuInit HDDMenuInit LCDMenuInit LEDMenuInit \
	ModchipMenuInit NetworkMenuInit ResetMenuInit SystemMenuInit TextMenuInit EepromMenuInit DiagnosticsMenuInit \
	UncommittedChangesMenuInit VideoMenuInit XBlastScriptMenuInit \
	DeveloperMenuActions EepromEditMenuActions FlashMenuActions MenuActions ModchipMenuActions NetworkMenuActions \
	SystemMenuActions ToolsMenuActions UncommittedChangesMenuActions VideoMenuActions XBlastScriptMenuActions \
	HDDInfoMenuActions HDDLockMenuActions HDDFormatMenuActions HDDSpeedTest SMARTMenuActions Theme \
	FtpServer FtpFiles WebUpload \
	def inet_chksum init mem memp netif pbuf stats tcp tcp_in tcp_out timeouts udp acd dhcp etharp ethernet icmp ip ip4 ip4_addr ip4_frag raw

vpath %.c $(sort $(dir $(shell find $(addprefix $(TOPDIR)/,drivers fs lib xblast lwip-2.2.1/src/core lwip-2.2.1/src/netif) -name '*.c')))

# Replaced by the __wrap_ functions of fakes.c, even though the original is in a file that's being tested.
WRAP := malloc calloc TextMenu ConfirmDialog ConfirmDialogOnce printk runScript FlashFileFromBuffer getMotherboardRevision isTSOPSplitCapable

# Finds buffer overruns, use after free, double free and leaks.
# Also ends the test on undefined behavior, except for what the firmware does on purpose:
# unaligned access (-fpack-struct) and shifting into the sign bit (1 << 31).
SANITIZE := -fsanitize=address,undefined -fno-sanitize=alignment,shift-base -fno-sanitize-recover=undefined
# These checks need a lot more stack
TEST_CFLAGS := $(CFLAGS) -DFAKE_FLASH -DTHREAD_STACK_SIZE=524288 $(SANITIZE) -g -fno-omit-frame-pointer

OBJECTS := $(patsubst %,$(BUILD)/%.o,$(TESTS) $(FIRMWARE) InterruptStubs host)
LINK     = $(CC) -m32 -no-pie $(SANITIZE) $(patsubst %,-Wl$(comma)--wrap=%,$(WRAP)) $(OBJECTS)
comma   := ,

run: $(BUILD)/tests
	$<

$(BUILD)/tests: $(OBJECTS) $(BUILD)/missing.o
	@$(LINK) $(BUILD)/missing.o -o $@

# Everything else the firmware refers to, mostly drivers. Calling one of these ends the test with its name.
$(BUILD)/missing.c: $(OBJECTS)
	@echo '#include "$(CURDIR)/host.h"' > $@
	@$(LINK) -o /dev/null 2>&1 | sed -n "s/.*undefined reference to [\`']\([A-Za-z0-9_]*\)'.*/\1/p" | sort -u | \
		sed 's/.*/void &(void) { hostMissing("&"); }/' >> $@

$(BUILD)/missing.o: $(BUILD)/missing.c
	@$(CC) -m32 -fno-pie -fno-builtin -w -c $< -o $@

# Uses the headers of the PC, not the ones of the firmware
$(BUILD)/host.o: host.c host.h Makefile | $(BUILD)
	@$(CC) -m32 -fno-pie -O1 -g -Wall -Werror $(SANITIZE) -c $< -o $@

$(BUILD)/%.o: %.c Makefile | $(BUILD)
	@$(CC) $(TEST_CFLAGS) $(DEPEND) -c $< -o $@

$(BUILD)/InterruptStubs.o: $(TOPDIR)/drivers/pci/InterruptStubs.S Makefile | $(BUILD)
	@$(CC) $(CFLAGS) $(DEPEND) -c $< -o $@

# setModchip() in fakes.c changes these
$(BUILD)/HardwareIdentifier.o: $(BUILD)/%.o: %.c Makefile | $(BUILD)
	@$(CC) $(TEST_CFLAGS) $(DEPEND) -c $< -o $@
	@objcopy --globalize-symbol=modchipId --globalize-symbol=isPreEditionFound $@

# These include firmware code that has the same names as the fakes of other tests
$(patsubst %,$(BUILD)/%.o,testAddress testBus testDiscBrowser testIconMenu testIso testKeyboard testLcd testLoader testModchip testSerialPort testSpi testThreads testTime testUsb testVideo testWebServer): $(BUILD)/%.o: %.c Makefile | $(BUILD)
	@$(CC) $(TEST_CFLAGS) $(DEPEND) -c $< -o $@
	@objcopy --keep-global-symbol=$* $@

$(BUILD):
	@mkdir -p $@

.PHONY: run

-include $(wildcard $(BUILD)/*.d)
