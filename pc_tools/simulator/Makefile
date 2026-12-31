# SPDX-License-Identifier: GPL-2.0-or-later

# XBlast OS as a normal program, in a window. Use "make simulator" from the main folder.
# DEBUG=1 and the other options of the main Makefile are used here too. FIRMWARE is the list of files in the real one.

# Remembers the headers each file uses. -MP: a deleted header isn't an error.
DEPEND := -MMD -MP

# A folder for each set of options
BUILD := $(TOPDIR)/output/obj/simulator-$(shell echo '$(CFLAGS) $(DEPEND)' | cksum | cut -d' ' -f1)

# What hardware.c does instead
REPLACED := BootStartup BootInterrupts InterruptStubs PciSetup cputools microcode Heap RamTestMenuActions ramtestEngine \
	ramtestBlob arith64 config hcd hub message ohci-hcd ohci-hub ohci-mem ohci-q ohci-dbg urb usb-debug usb BootUSB xpad xremote usbkey usbstorage forcedeth

XBOX := hardware fakeDrive fakeLcd $(filter-out $(REPLACED),$(FIRMWARE))

vpath %.c $(TOPDIR)/pc_tools/tests $(sort $(dir $(shell find $(addprefix $(TOPDIR)/,boot drivers fs lib xblast lwip-2.2.1) -name '*.c' -not -path '*/makefsdata/*')))

# Stops at a memory problem or undefined behavior, the same as in pc_tools/tests/Makefile
SANITIZE := -fsanitize=address,undefined -fno-sanitize=alignment,shift-base -fno-sanitize-recover=undefined
# These checks need a lot more stack
XBOX_CFLAGS := $(CFLAGS) -DFAKE_FLASH -DTHREAD_STACK_SIZE=524288 -include $(CURDIR)/hardware.h $(SANITIZE) -g -fno-omit-frame-pointer
PC_CFLAGS := -O1 -g -Wall -Werror -I$(TOPDIR) -DSOURCE_FOLDER='"$(TOPDIR)"' $(DEPEND)

OBJECTS := $(patsubst %,$(BUILD)/%.o,$(XBOX) pc)
LINK     = $(CC) -m32 -no-pie $(SANITIZE) -Wl,--wrap=printTextSPI $(OBJECTS)

# In bin/, next to each other
all: $(BUILD)/simulatorXbox $(BUILD)/simulator
	@mkdir -p $(TOPDIR)/output/simulator
	@cp $^ $(TOPDIR)/bin/

$(BUILD)/simulatorXbox: $(OBJECTS) $(BUILD)/missing.o
	@$(LINK) $(BUILD)/missing.o -o $@

# Everything else the firmware refers to. Calling one of these ends the simulator with its name.
$(BUILD)/missing.c: $(OBJECTS)
	@echo '#include "$(TOPDIR)/pc_tools/tests/host.h"' > $@
	@$(LINK) -o /dev/null 2>&1 | sed -n "s/.*undefined reference to [\`']\([A-Za-z0-9_]*\)'.*/\1/p" | sort -u | \
		sed 's/.*/void &(void) { hostMissing("&"); }/' >> $@

$(BUILD)/missing.o: $(BUILD)/missing.c
	@$(CC) -m32 -fno-pie -fno-builtin -w -c $< -o $@

# Uses the headers of the PC, not the ones of the firmware
$(BUILD)/pc.o: pc.c Makefile | $(BUILD)
	@$(CC) -m32 -fno-pie $(PC_CFLAGS) $(SANITIZE) -c $< -o $@

# 64-bit on most PCs, that's what SDL2 is installed for
$(BUILD)/simulator: window.c Makefile | $(BUILD)
	@pkg-config --exists sdl2 || { echo 'The simulator needs SDL2 (libsdl2-dev on Debian and Ubuntu).'; exit 1; }
	@gcc $(PC_CFLAGS) $(shell pkg-config --cflags sdl2 2>/dev/null) $< -o $@ $(shell pkg-config --libs sdl2 2>/dev/null)

$(BUILD)/%.o: %.c Makefile | $(BUILD)
	@$(CC) $(XBOX_CFLAGS) $(DEPEND) -c $< -o $@

$(BUILD):
	@mkdir -p $@

.PHONY: all

-include $(wildcard $(BUILD)/*.d)
