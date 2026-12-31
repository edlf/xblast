# SPDX-License-Identifier: GPL-2.0-or-later

O_TARGET := ramtestEngine.o ramtestBlob.o

include $(TOPDIR)/Rules.make

# The standalone tester is a separate, position independent program embedded in ramtestBlob.o
STANDALONE        := $(TOPDIR)/output/obj/ramtestStandalone
STANDALONE_CFLAGS := -Os -march=pentium3 -mno-mmx -mno-sse -mno-80387 -m32 -Werror -Wall -Wstrict-prototypes -Wwrite-strings \
	-ffreestanding -fPIE -fno-stack-protector -fno-asynchronous-unwind-tables -fcf-protection=none -fomit-frame-pointer \
	-U_FORTIFY_SOURCE -I$(TOPDIR)/lib/misc -I$(TOPDIR)/drivers/pci -I$(TOPDIR)/drivers/video
STANDALONE_SRC    := ramtestStandaloneStart.S ramtestStandalone.c ramtestEngine.c
STANDALONE_OBJ    := $(addprefix $(TOPDIR)/output/obj/standalone_, $(addsuffix .o, $(basename $(STANDALONE_SRC))))
STANDALONE_DEPS   := Makefile $(TOPDIR)/output/obj/flags $(wildcard *.h) $(TOPDIR)/lib/misc/fontvga.h $(TOPDIR)/drivers/pci/i2cRegisters.h \
	$(TOPDIR)/drivers/video/gpu.h

$(TOPDIR)/output/obj/standalone_%.o: %.c $(STANDALONE_DEPS)
	$(CC) $(STANDALONE_CFLAGS) -o $@ -c $<

$(TOPDIR)/output/obj/standalone_%.o: %.S $(STANDALONE_DEPS)
	$(CC) $(STANDALONE_CFLAGS) -o $@ -c $<

# Link at two addresses. Any difference is something that would break once the tester moves.
$(STANDALONE).bin: $(STANDALONE_OBJ) ramtestStandalone.ld
	$(LD) -T ramtestStandalone.ld --defsym=LOAD_BASE=0 -o $(STANDALONE).elf $(STANDALONE_OBJ)
	$(LD) -T ramtestStandalone.ld --defsym=LOAD_BASE=0x1230000 -o $(STANDALONE)_moved.elf $(STANDALONE_OBJ)
	$(OBJCOPY) --output-target=binary --only-section=.image $(STANDALONE).elf $@
	$(OBJCOPY) --output-target=binary --only-section=.image $(STANDALONE)_moved.elf $(STANDALONE)_moved.bin
	cmp $@ $(STANDALONE)_moved.bin || { rm -f $@; echo "Standalone RAM tester is not position independent"; exit 1; }

# CFLAGS comes from the command line, so it takes an override to add to it
$(TOPDIR)/output/obj/ramtestBlob.o: override CFLAGS += -DRAMTEST_STANDALONE_BIN='"$(STANDALONE).bin"'
$(TOPDIR)/output/obj/ramtestBlob.o: $(STANDALONE).bin
