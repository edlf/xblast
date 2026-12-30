# SPDX-License-Identifier: GPL-2.0-or-later

PREFIX = #i686-linux-gnu-
CC	= ${PREFIX}gcc

# Make this a flash-based RAM test BIOS
BUILD_RAMTEST := 0

# Test lower half of 256MB of RAM (versus lower half of 128MB)
RAMTEST_256MB := 1

# run make with "DEBUG=1" argument to enable extra debug
DEBUG := 0

# Override TSOP control availability based on Xbox Revision
TSOPCTRL := 0

# Generates VGA enabled by default image. Does not override existing setting in flash.
VGA := 0
LWIPFOLDER := lwip-2.2.1

# Changed from the default of 0x3000 to allow for more xcodes and flash code
INCLUDE_ALL = -DBL_END_ADDR=0x3600 -DBUILD_RAMTEST=$(BUILD_RAMTEST) -DRAMTEST_256MB=$(RAMTEST_256MB)

INCLUDE = \
	-I$(TOPDIR)/ \
	-I./ \
	-I$(TOPDIR)/boot_xbe/ \
	-I$(TOPDIR)/include \
	-I$(TOPDIR)/output/obj \
	-I$(TOPDIR)/drivers/cpu \
	-I$(TOPDIR)/drivers/flash \
	-I$(TOPDIR)/drivers/ide \
	-I$(TOPDIR)/drivers/pci \
	-I$(TOPDIR)/drivers/video \
	-I$(TOPDIR)/fs/cdrom \
	-I$(TOPDIR)/fs/drive \
	-I$(TOPDIR)/fs/fat \
	-I$(TOPDIR)/fs/fatx \
	-I$(TOPDIR)/lib/crypt \
	-I$(TOPDIR)/lib/eeprom \
	-I$(TOPDIR)/lib/misc \
	-I$(TOPDIR)/xblast/flash \
	-I$(TOPDIR)/xblast/menu \
	-I$(TOPDIR)/xblast/menu/actions \
	-I$(TOPDIR)/xblast/menu/iconmenu \
	-I$(TOPDIR)/xblast/menu/textmenu \
	-I$(TOPDIR)/xblast/modchip \
	-I$(TOPDIR)/xblast/network \
	-I$(TOPDIR)/$(LWIPFOLDER) \
	-I$(TOPDIR)/$(LWIPFOLDER)/src/include \
	-I$(TOPDIR)/$(LWIPFOLDER)/src/include/lwip/apps

#These are intended to be non-overridable.
CROM_CFLAGS = $(INCLUDE) $(INCLUDE_ALL)

#You can override these if you wish.
CFLAGS = $(INCLUDE_ALL) -Os -march=pentium3 -m32 -Werror -Wstrict-prototypes -Wreturn-type -pipe -fomit-frame-pointer -fpack-struct -ffreestanding -Wno-address-of-packed-member -fno-zero-initialized-in-bss -fno-stack-protector -U_FORTIFY_SOURCE -fno-PIC -Wall
2BL_CFLAGS = -O2 -march=pentium -m32 -Werror -Wstrict-prototypes -Wreturn-type -pipe -fomit-frame-pointer -fpack-struct -ffreestanding -fno-zero-initialized-in-bss -fno-stack-protector -fno-PIC -Wall

LD      = ${PREFIX}ld
OBJCOPY = ${PREFIX}objcopy

export CC LD OBJCOPY

TOPDIR  := $(shell /bin/pwd)
SUBDIRS	= fs drivers lib boot $(LWIPFOLDER) xblast

ifeq ($(DEBUG), 1)
DEBUG_FLAGS = -DDEV_FEATURES -DSPITRACE
CROM_CFLAGS += $(DEBUG_FLAGS)
endif

ifeq ($(TSOPCTRL), 1)
CROM_CFLAGS += -DCUSTOM_TSOP
endif

ifeq ($(VGA), 1)
CROM_CFLAGS += -DDEFAULT_ENABLE_VGA
endif

LDFLAGS-ROM     = -s -S -T $(TOPDIR)/scripts/ldscript-crom.ld
LDFLAGS-XBEBOOT = -s -S -T $(TOPDIR)/scripts/xbeboot.ld
LDFLAGS-ROMBOOT = -s -S -T $(TOPDIR)/boot_rom/bootrom.ld

# The XBE and the loader both use it
OBJECT-UNPACK = $(TOPDIR)/output/obj/unpack.o

# xbeboot.o has the header, it must be the first one
OBJECTS-XBE = $(TOPDIR)/output/obj/xbeboot.o
OBJECTS-XBE += $(OBJECT-UNPACK)

OBJECTS-ROMBOOT = $(addprefix $(TOPDIR)/output/obj/, \
	2bBootStartup.o 2bPicResponseAction.o 2bBootStartBios.o sha1.o 2bBootLibrary.o)

OBJECTS-CROM = $(addprefix $(TOPDIR)/output/obj/, \
	Boot.o BootStartup.o BootResetAction.o i2cio.o pci.o PciSetup.o BootVgaInitialization.o VideoInitialization.o \
	conexant.o focus.o xcalibur.o BootIde.o BootHddKey.o rc4.o sha1.o BootVideoHelpers.o Theme.o print.o string.o \
	sortHelpers.o rand.o vsprintf.o timeManagement.o statusMessages.o LED.o IconMenu.o IconMenuInit.o TextMenu.o \
	TextMenuInit.o BankSelectMenuInit.o VideoMenuInit.o ResetMenuInit.o HDDMenuInit.o LEDMenuInit.o \
	SystemMenuInit.o EepromMenuInit.o DiagnosticsMenuInit.o DeveloperMenuInit.o ModchipMenuInit.o \
	NetworkMenuInit.o LCDMenuInit.o EepromEditMenuInit.o XBlastScriptMenuInit.o UncommittedChangesMenuInit.o \
	MenuActions.o VideoMenuActions.o InfoMenuActions.o ResetMenuActions.o FlashMenuActions.o \
	HDDInfoMenuActions.o HDDLockMenuActions.o HDDFormatMenuActions.o HDDSpeedTest.o SMARTMenuActions.o \
	CDMenuActions.o LEDMenuActions.o ToolsMenuActions.o RamTestMenuActions.o OnScreenKeyboard.o \
	ModchipMenuActions.o LCDMenuActions.o SystemMenuActions.o DeveloperMenuActions.o NetworkMenuActions.o \
	EepromEditMenuActions.o XBlastScriptMenuActions.o UncommittedChangesMenuActions.o iso9660.o Heap.o cputools.o \
	microcode.o BootInterrupts.o InterruptStubs.o FlashLowLevel.o FlashDriver.o OSImage.o FlashUi.o BootEEPROM.o \
	ModchipControl.o ModchipBanks.o Modxo.o ModxoLCD.o PrometheOS.o UserBanks.o Xenium.o XeniumOS.o BootLCD.o LCDRingBuffer.o BootFAT.o FATFolder.o BootFATX.o Drive.o \
	ProgressBar.o ScrollBar.o ConfirmDialog.o DumpFile.o FileBrowser.o FileExplorer.o FileOperations.o \
	USBDrives.o md5.o crc32.o strtol.o backgroundTasks.o xblastScriptEngine.o functionsAccessor.o xblastSettings.o \
	xblastSettingsChangeTracker.o xblastSettingsDefs.o xblastSettingsImportExport.o PowerManagement.o \
	HardwareIdentifier.o WebServerOps.o WebUpload.o FtpServer.o FtpFiles.o)

# RAM test
OBJECTS-CROM += $(addprefix $(TOPDIR)/output/obj/, \
	ramtestEngine.o ramtestBlob.o)

# Arith64
OBJECTS-CROM += $(TOPDIR)/output/obj/arith64.o

# USB
OBJECTS-CROM += $(addprefix $(TOPDIR)/output/obj/, \
	config.o hcd.o hub.o message.o ohci-hcd.o urb.o usb-debug.o usb.o BootUSB.o xpad.o xremote.o usbkey.o \
	usbstorage.o risefall.o)

# Network driver
OBJECTS-CROM += $(TOPDIR)/output/obj/forcedeth.o

OBJECTS-LWIP = $(addprefix $(TOPDIR)/output/obj/,def.o err.o ethernetif.o inet_chksum.o init.o mem.o memp.o netif.o pbuf.o raw.o stats.o sys.o tcp.o tcp_in.o tcp_out.o timeouts.o udp.o acd.o dhcp.o icmp.o ip4.o ip4_addr.o ip4_frag.o etharp.o fs.o httpd.o ethernet.o ip.o)
OBJECTS-CROM += $(OBJECTS-LWIP)

export INCLUDE
export TOPDIR

.PHONY: all clean test simulator scriptchecker xdecoder dummy cromsubdirs 2blsubdirs
.DELETE_ON_ERROR:

# Only what changed is compiled again. "make clean" starts over.
all: output/XBlast\ OS.xbe output/XBlast\ OS\ habibi.xbe output/XBlast\ OS.bin

$(shell mkdir -p bin output/obj)

# Changes when the options do (DEBUG=1...), then everything is compiled again
ALL_FLAGS = $(CC) $(LD) $(CFLAGS) $(CROM_CFLAGS) $(2BL_CFLAGS)
$(TOPDIR)/output/obj/flags: dummy
	@echo '$(subst ','\'',$(ALL_FLAGS))' | cmp -s - $@ || echo '$(subst ','\'',$(ALL_FLAGS))' > $@

# Changes with the commit, then only the files that use it are compiled again. Empty without git.
# Ends with -dirty if there are uncommitted changes.
GIT_HASH := $(shell git describe --always --dirty --exclude='*' 2>/dev/null)
GIT_HASH_H := $(TOPDIR)/output/obj/gitHash.h
$(GIT_HASH_H): dummy
	@echo '#define GIT_HASH "$(if $(GIT_HASH), [$(GIT_HASH)])"' | cmp -s - $@ || echo '#define GIT_HASH "$(if $(GIT_HASH), [$(GIT_HASH)])"' > $@

cromsubdirs: $(patsubst %, _dir_%, $(SUBDIRS))
$(patsubst %, _dir_%, $(SUBDIRS)) : dummy $(TOPDIR)/output/obj/flags $(GIT_HASH_H)
	$(MAKE) CFLAGS="$(CFLAGS) $(CROM_CFLAGS)" -C $(patsubst _dir_%, %, $@) INCLUDE_ALL="$(INCLUDE_ALL)"

2blsubdirs: $(patsubst %, _dir_%, boot_rom)
$(patsubst %, _dir_%, boot_rom) : dummy $(TOPDIR)/output/obj/flags
	$(MAKE) CFLAGS="$(2BL_CFLAGS) $(INCLUDE)" -C $(patsubst _dir_%, %, $@) INCLUDE_ALL="$(INCLUDE_ALL)"

# Compiled by the Makefiles of their folders. The empty command makes this one look if they changed.
$(sort $(OBJECTS-CROM) $(OBJECTS-ROMBOOT)): cromsubdirs 2blsubdirs ;

dummy:

# Test parts of the firmware on this computer
test: scriptchecker $(GIT_HASH_H)
	@$(MAKE) --no-print-directory CFLAGS="$(CFLAGS) $(CROM_CFLAGS)" -C pc_tools/tests
	bin/scriptChecker pc_tools/scriptChecker/good.script
	for script in docs/example_scripts/*.script; do bin/scriptChecker $$script || exit 1; done
	bin/scriptChecker pc_tools/scriptChecker/bad.script | diff pc_tools/scriptChecker/bad.expected -

clean:
	rm -rf $(TOPDIR)/output/obj
	rm -f $(TOPDIR)/output/*.bin
	rm -f $(TOPDIR)/output/*.xbe
	rm -f $(TOPDIR)/bin/imagebld
	rm -f $(TOPDIR)/bin/scriptChecker
	rm -f $(TOPDIR)/bin/simulator $(TOPDIR)/bin/simulatorXbox
	rm -f $(TOPDIR)/bin/xdecoder
	rm -f $(TOPDIR)/bin/makefsdata
	rm -f $(TOPDIR)/bin/xbedump
	rm -f $(FSDATA)
	$(MAKE) -C $(TOPDIR)/pc_tools/xbedump clean

output/obj/image-crom.bin: $(OBJECTS-CROM) scripts/ldscript-crom.ld Makefile
	${LD} -o output/obj/image-crom.elf ${OBJECTS-CROM} ${LDFLAGS-ROM} -Map $(TOPDIR)/output/obj/image-crom.map
	${OBJCOPY} --output-target=binary --strip-all output/obj/image-crom.elf $@

$(TOPDIR)/output/obj/xbeboot.o: boot_xbe/xbeboot.S $(TOPDIR)/output/obj/flags Makefile
	$(CC) ${CFLAGS} -MMD -MP -c -o $@ $<

# No SSE, the XBE runs it in a thread of the Xbox kernel
$(TOPDIR)/output/obj/unpack.o: boot_xbe/unpack.c $(TOPDIR)/output/obj/flags Makefile
	$(CC) ${CFLAGS} -march=pentium -MMD -MP -c -o $@ $<

output/obj/xbeboot.bin: $(OBJECTS-XBE) scripts/xbeboot.ld
	${LD} -o $(TOPDIR)/output/obj/xbeboot.elf ${OBJECTS-XBE} ${LDFLAGS-XBEBOOT}
	${OBJCOPY} --output-target=binary --strip-all $(TOPDIR)/output/obj/xbeboot.elf $@

output/obj/2blimage.bin: $(OBJECTS-ROMBOOT) $(OBJECT-UNPACK) boot_rom/bootrom.ld Makefile
	${LD} -o $(TOPDIR)/output/obj/2lbimage.elf ${OBJECTS-ROMBOOT} ${OBJECT-UNPACK} ${LDFLAGS-ROMBOOT} -Map $(TOPDIR)/output/obj/2lbimage.map
	${OBJCOPY} --output-target=binary --strip-all $(TOPDIR)/output/obj/2lbimage.elf $@

# These run on this computer, so don't use a cross compiler...
vpath %.c pc_tools/imagebld lib/crypt lib/misc
output/obj/host_%.o: %.c $(TOPDIR)/output/obj/flags Makefile
	gcc $(INCLUDE_ALL) -I$(TOPDIR)/output/obj -Ilib/crypt -Ilib/misc -MMD -MP -o $@ -c $<

output/obj/host_imagebld.o: $(GIT_HASH_H)

bin/imagebld: output/obj/host_imagebld.o output/obj/host_sha1.o output/obj/host_md5.o output/obj/host_crc32.o
	gcc -o $@ $^

bin/xbedump: $(wildcard pc_tools/xbedump/*.c pc_tools/xbedump/*.h) pc_tools/xbedump/Makefile lib/crypt/sha1.c lib/crypt/sha1.h
	$(MAKE) -C $(TOPDIR)/pc_tools/xbedump
	cp $(TOPDIR)/pc_tools/xbedump/xbe $@

# The pages of the web server, as C code. The folder itself changes when a page is added or removed.
WEBPAGES := $(TOPDIR)/xblast/network/pages
HTTPDIR := $(TOPDIR)/$(LWIPFOLDER)/src/apps/http
FSDATA  := $(HTTPDIR)/fsdata.c
_dir_$(LWIPFOLDER): $(FSDATA)

bin/makefsdata: $(HTTPDIR)/makefsdata/makefsdata.c Makefile
	gcc -I"$(TOPDIR)/$(LWIPFOLDER)" -I"$(TOPDIR)/$(LWIPFOLDER)/src/include" -I"$(TOPDIR)" -Og -Wall -MMD -MP -MF output/obj/makefsdata.d -MT $@ -o $@ $<

$(FSDATA): bin/makefsdata $(shell find $(WEBPAGES))
	bin/makefsdata "$(WEBPAGES)" -e -nossi
	mv fsdata.c $@

-include $(wildcard output/obj/xbeboot.d output/obj/unpack.d output/obj/host_*.d output/obj/makefsdata.d)

# The menus in a window on this computer: bin/simulator --help
simulator: $(GIT_HASH_H) $(FSDATA)
	@$(MAKE) --no-print-directory CFLAGS="$(CFLAGS) $(CROM_CFLAGS)" FIRMWARE="$(basename $(notdir $(OBJECTS-CROM)))" -C pc_tools/simulator

# Finds mistakes in a script: bin/scriptChecker file.script
SCRIPTCHECKER := pc_tools/scriptChecker/scriptChecker.c pc_tools/scriptChecker/functionsAccessor.c xblast/scriptEngine/xblastScriptEngine.c
scriptchecker:
	gcc -g -Wall -Werror -fsanitize=address,undefined -fno-sanitize-recover=undefined -DSCRIPTCHECKER -Ipc_tools/scriptChecker -idirafter include -idirafter xblast/modchip -o bin/scriptChecker $(SCRIPTCHECKER)

# Lists the X-codes of a BIOS image: bin/xdecoder bios.bin
xdecoder:
	gcc -O2 -Wall -Werror -o bin/xdecoder pc_tools/xdecoder/xdecoder.c

# The end of a gzip file is the CRC32 and the size of the original.
# unpack.c only works with these filters, lc=0, lp=0 and pb=0. The other options only change how small it gets.
output/obj/c.lzma: output/obj/image-crom.bin Makefile
	xz --format=raw --x86 --lzma1=preset=9e,dict=4MiB,lc=0,lp=0,pb=0,mf=bt2,nice=273 --stdout $< > $@.tmp
	gzip -n < $< | tail -c 8 >> $@.tmp
	mv $@.tmp $@

# Only finished files go to output/ itself
output/XBlast\ OS.xbe: output/obj/xbeboot.bin output/obj/c.lzma bin/imagebld
	cp output/obj/xbeboot.bin output/obj/xbeboot.xbe
	bin/imagebld -xbe output/obj/xbeboot.xbe output/obj/c.lzma
	mv output/obj/xbeboot.xbe "$@"

# xbedump writes to out.xbe in the current folder
output/XBlast\ OS\ habibi.xbe: output/XBlast\ OS.xbe bin/xbedump
	cd output/obj && ../../bin/xbedump "../../$<" -habibi
	mv output/obj/out.xbe "$@"

output/XBlast\ OS.bin: output/obj/2blimage.bin output/obj/c.lzma bin/imagebld
	bin/imagebld -rom output/obj/2blimage.bin output/obj/c.lzma output/obj/XBlast\ OS.bin
	mv output/obj/XBlast\ OS.bin "$@"
