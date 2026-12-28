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
	-I$(TOPDIR)/drivers/cpu \
	-I$(TOPDIR)/drivers/flash \
	-I$(TOPDIR)/drivers/ide \
	-I$(TOPDIR)/drivers/video \
	-I$(TOPDIR)/fs/cdrom \
	-I$(TOPDIR)/fs/fat \
	-I$(TOPDIR)/fs/fatx \
	-I$(TOPDIR)/lib/cromwell/font \
	-I$(TOPDIR)/lib/crypt \
	-I$(TOPDIR)/lib/eeprom \
	-I$(TOPDIR)/lib/jpeg/ \
	-I$(TOPDIR)/lib/misc \
	-I$(TOPDIR)/menu \
	-I$(TOPDIR)/menu/actions \
	-I$(TOPDIR)/menu/iconmenu \
	-I$(TOPDIR)/menu/textmenu \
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
SUBDIRS	= fs drivers lib boot menu $(LWIPFOLDER) xblast
# NIC Drivers
ETH_SUBDIRS = etherboot
ETH_INCLUDE =  -I$(TOPDIR)/include/linux -I$(TOPDIR)/etherboot/include -I$(TOPDIR)/etherboot/arch/i386/include -I$(TOPDIR)
ETH_CFLAGS  =  -Os -march=pentium3 -m32 -Werror -Wreturn-type $(ETH_INCLUDE) -Wstrict-prototypes -fomit-frame-pointer -pipe -ffreestanding -fno-stack-protector -U_FORTIFY_SOURCE -fno-zero-initialized-in-bss -fno-PIC -Wall

ifeq ($(DEBUG), 1)
DEBUG_FLAGS = -DDEV_FEATURES -DSPITRACE
CROM_CFLAGS += $(DEBUG_FLAGS)
ETH_CFLAGS += $(DEBUG_FLAGS)
endif

ifeq ($(TSOPCTRL), 1)
CROM_CFLAGS += -DCUSTOM_TSOP
ETH_CFLAGS += -DCUSTOM_TSOP
endif

ifeq ($(VGA), 1)
CROM_CFLAGS += -DDEFAULT_ENABLE_VGA
endif

LDFLAGS-ROM     = -s -S -T $(TOPDIR)/scripts/ldscript-crom.ld
LDFLAGS-XBEBOOT = -s -S -T $(TOPDIR)/scripts/xbeboot.ld
LDFLAGS-ROMBOOT = -s -S -T $(TOPDIR)/boot_rom/bootrom.ld

OBJECTS-XBE = $(TOPDIR)/boot_xbe/xbeboot.o

OBJECTS-ROMBOOT = $(TOPDIR)/obj/2bBootStartup.o
OBJECTS-ROMBOOT += $(TOPDIR)/obj/2bPicResponseAction.o
OBJECTS-ROMBOOT += $(TOPDIR)/obj/2bBootStartBios.o
OBJECTS-ROMBOOT += $(TOPDIR)/obj/sha1.o
OBJECTS-ROMBOOT += $(TOPDIR)/obj/2bBootLibrary.o
OBJECTS-ROMBOOT += $(TOPDIR)/obj/misc.o

OBJECTS-CROM = $(TOPDIR)/obj/Boot.o
OBJECTS-CROM += $(TOPDIR)/obj/BootStartup.o
OBJECTS-CROM += $(TOPDIR)/obj/BootResetAction.o
OBJECTS-CROM += $(TOPDIR)/obj/i2cio.o
OBJECTS-CROM += $(TOPDIR)/obj/pci.o
OBJECTS-CROM += $(TOPDIR)/obj/BootVgaInitialization.o
OBJECTS-CROM += $(TOPDIR)/obj/VideoInitialization.o
OBJECTS-CROM += $(TOPDIR)/obj/conexant.o
OBJECTS-CROM += $(TOPDIR)/obj/focus.o
OBJECTS-CROM += $(TOPDIR)/obj/xcalibur.o
OBJECTS-CROM += $(TOPDIR)/obj/BootIde.o
OBJECTS-CROM += $(TOPDIR)/obj/BootHddKey.o
OBJECTS-CROM += $(TOPDIR)/obj/rc4.o
OBJECTS-CROM += $(TOPDIR)/obj/sha1.o
OBJECTS-CROM += $(TOPDIR)/obj/BootVideoHelpers.o
OBJECTS-CROM += $(TOPDIR)/obj/cromString.o
OBJECTS-CROM += $(TOPDIR)/obj/string.o
OBJECTS-CROM += $(TOPDIR)/obj/sortHelpers.o
OBJECTS-CROM += $(TOPDIR)/obj/rand.o
OBJECTS-CROM += $(TOPDIR)/obj/vsprintf.o
OBJECTS-CROM += $(TOPDIR)/obj/timeManagement.o
OBJECTS-CROM += $(TOPDIR)/obj/Gentoox.o
OBJECTS-CROM += $(TOPDIR)/obj/LED.o
OBJECTS-CROM += $(TOPDIR)/obj/IconMenu.o
OBJECTS-CROM += $(TOPDIR)/obj/IconMenuInit.o
OBJECTS-CROM += $(TOPDIR)/obj/TextMenu.o
OBJECTS-CROM += $(TOPDIR)/obj/TextMenuInit.o
OBJECTS-CROM += $(TOPDIR)/obj/BankSelectMenuInit.o
OBJECTS-CROM += $(TOPDIR)/obj/VideoMenuInit.o
OBJECTS-CROM += $(TOPDIR)/obj/ResetMenuInit.o
OBJECTS-CROM += $(TOPDIR)/obj/CDMenuInit.o
OBJECTS-CROM += $(TOPDIR)/obj/HDDMenuInit.o
OBJECTS-CROM += $(TOPDIR)/obj/LEDMenuInit.o
OBJECTS-CROM += $(TOPDIR)/obj/SystemMenuInit.o
OBJECTS-CROM += $(TOPDIR)/obj/ToolsMenuInit.o
OBJECTS-CROM += $(TOPDIR)/obj/DeveloperMenuInit.o
OBJECTS-CROM += $(TOPDIR)/obj/ModchipMenuInit.o
OBJECTS-CROM += $(TOPDIR)/obj/NetworkMenuInit.o
OBJECTS-CROM += $(TOPDIR)/obj/LCDMenuInit.o
OBJECTS-CROM += $(TOPDIR)/obj/EepromEditMenuInit.o
OBJECTS-CROM += $(TOPDIR)/obj/XBlastScriptMenuInit.o
OBJECTS-CROM += $(TOPDIR)/obj/UncommittedChangesMenuInit.o
OBJECTS-CROM += $(TOPDIR)/obj/MenuActions.o
OBJECTS-CROM += $(TOPDIR)/obj/VideoMenuActions.o
OBJECTS-CROM += $(TOPDIR)/obj/InfoMenuActions.o
OBJECTS-CROM += $(TOPDIR)/obj/ResetMenuActions.o
OBJECTS-CROM += $(TOPDIR)/obj/FlashMenuActions.o
OBJECTS-CROM += $(TOPDIR)/obj/HDDMenuActions.o
OBJECTS-CROM += $(TOPDIR)/obj/CDMenuActions.o
OBJECTS-CROM += $(TOPDIR)/obj/LEDMenuActions.o
OBJECTS-CROM += $(TOPDIR)/obj/ToolsMenuActions.o
OBJECTS-CROM += $(TOPDIR)/obj/RamTestMenuActions.o
OBJECTS-CROM += $(TOPDIR)/obj/OnScreenKeyboard.o
OBJECTS-CROM += $(TOPDIR)/obj/ModchipMenuActions.o
OBJECTS-CROM += $(TOPDIR)/obj/LCDMenuActions.o
OBJECTS-CROM += $(TOPDIR)/obj/SystemMenuActions.o
OBJECTS-CROM += $(TOPDIR)/obj/DeveloperMenuActions.o
OBJECTS-CROM += $(TOPDIR)/obj/NetworkMenuActions.o
OBJECTS-CROM += $(TOPDIR)/obj/EepromEditMenuActions.o
OBJECTS-CROM += $(TOPDIR)/obj/XBlastScriptMenuActions.o
OBJECTS-CROM += $(TOPDIR)/obj/UncommittedChangesMenuActions.o
OBJECTS-CROM += $(TOPDIR)/obj/iso9660.o
OBJECTS-CROM += $(TOPDIR)/obj/BootLibrary.o
OBJECTS-CROM += $(TOPDIR)/obj/cputools.o
OBJECTS-CROM += $(TOPDIR)/obj/microcode.o
OBJECTS-CROM += $(TOPDIR)/obj/BootInterrupts.o
OBJECTS-CROM += $(TOPDIR)/obj/nanojpeg.o
OBJECTS-CROM += $(TOPDIR)/obj/FlashLowLevel.o
OBJECTS-CROM += $(TOPDIR)/obj/FlashDriver.o
OBJECTS-CROM += $(TOPDIR)/obj/FlashHelpers.o
OBJECTS-CROM += $(TOPDIR)/obj/FlashUi.o
OBJECTS-CROM += $(TOPDIR)/obj/BootEEPROM.o
OBJECTS-CROM += $(TOPDIR)/obj/BootLPCMod.o
OBJECTS-CROM += $(TOPDIR)/obj/BootLCD.o
OBJECTS-CROM += $(TOPDIR)/obj/LCDRingBuffer.o
OBJECTS-CROM += $(TOPDIR)/obj/BootFAT.o
OBJECTS-CROM += $(TOPDIR)/obj/FATFolder.o
OBJECTS-CROM += $(TOPDIR)/obj/BootFATX.o
OBJECTS-CROM += $(TOPDIR)/obj/ProgressBar.o
OBJECTS-CROM += $(TOPDIR)/obj/ConfirmDialog.o
OBJECTS-CROM += $(TOPDIR)/obj/DumpFile.o
OBJECTS-CROM += $(TOPDIR)/obj/FileBrowser.o
OBJECTS-CROM += $(TOPDIR)/obj/USBDrives.o
OBJECTS-CROM += $(TOPDIR)/obj/md5.o
OBJECTS-CROM += $(TOPDIR)/obj/crc32.o
OBJECTS-CROM += $(TOPDIR)/obj/strtol.o
OBJECTS-CROM += $(TOPDIR)/obj/cromSystem.o
OBJECTS-CROM += $(TOPDIR)/obj/xblastScriptEngine.o
OBJECTS-CROM += $(TOPDIR)/obj/functionsAccessor.o
OBJECTS-CROM += $(TOPDIR)/obj/xblastSettings.o
OBJECTS-CROM += $(TOPDIR)/obj/xblastSettingsChangeTracker.o
OBJECTS-CROM += $(TOPDIR)/obj/xblastSettingsDefs.o
OBJECTS-CROM += $(TOPDIR)/obj/xblastSettingsImportExport.o
OBJECTS-CROM += $(TOPDIR)/obj/PowerManagement.o
OBJECTS-CROM += $(TOPDIR)/obj/HardwareIdentifier.o
# RAM test
OBJECTS-CROM += $(TOPDIR)/obj/ramtestEngine.o
OBJECTS-CROM += $(TOPDIR)/obj/ramtestBlob.o
# Arith64
OBJECTS-CROM += $(TOPDIR)/obj/arith64.o

#USB
OBJECTS-CROM += $(TOPDIR)/obj/config.o
OBJECTS-CROM += $(TOPDIR)/obj/hcd-pci.o
OBJECTS-CROM += $(TOPDIR)/obj/hcd.o
OBJECTS-CROM += $(TOPDIR)/obj/hub.o
OBJECTS-CROM += $(TOPDIR)/obj/message.o
OBJECTS-CROM += $(TOPDIR)/obj/ohci-hcd.o
OBJECTS-CROM += $(TOPDIR)/obj/buffer_simple.o
OBJECTS-CROM += $(TOPDIR)/obj/urb.o
OBJECTS-CROM += $(TOPDIR)/obj/usb-debug.o
OBJECTS-CROM += $(TOPDIR)/obj/usb.o
OBJECTS-CROM += $(TOPDIR)/obj/BootUSB.o
OBJECTS-CROM += $(TOPDIR)/obj/usbwrapper.o
OBJECTS-CROM += $(TOPDIR)/obj/linuxwrapper.o
OBJECTS-CROM += $(TOPDIR)/obj/xpad.o
OBJECTS-CROM += $(TOPDIR)/obj/xremote.o
OBJECTS-CROM += $(TOPDIR)/obj/usbkey.o
OBJECTS-CROM += $(TOPDIR)/obj/usbstorage.o
OBJECTS-CROM += $(TOPDIR)/obj/risefall.o

# NIC Drivers
OBJECTS-CROM += $(TOPDIR)/obj/nic.o
OBJECTS-CROM += $(TOPDIR)/obj/xbox.o
OBJECTS-CROM += $(TOPDIR)/obj/forcedeth.o
OBJECTS-CROM += $(TOPDIR)/obj/xbox_pci.o
OBJECTS-CROM += $(TOPDIR)/obj/etherboot_config.o

OBJECTS-LWIP = $(addprefix $(TOPDIR)/obj/,def.o err.o ethernetif.o inet_chksum.o init.o mem.o memp.o netif.o pbuf.o raw.o stats.o sys.o tcp.o tcp_in.o tcp_out.o timeouts.o udp.o acd.o dhcp.o icmp.o ip4.o ip4_addr.o ip4_frag.o etharp.o fs.o httpd.o ethernet.o ip.o)


OBJECTS-CROM += $(OBJECTS-LWIP)

export INCLUDE
export TOPDIR

.PHONY: all clean test scriptchecker

all: makefsdata
	@$(MAKE) --no-print-directory ethsubdirs cromsubdirs xbeboot xromwell.xbe obj/image-crom.bin cromwell.bin imagecompress habibi 256KBBinGen crcbin INCLUDE_ALL="$(INCLUDE_ALL)"

ethsubdirs: $(patsubst %, _dir_%, $(ETH_SUBDIRS))
$(patsubst %, _dir_%, $(ETH_SUBDIRS)) : dummy
	$(MAKE) CFLAGS="$(ETH_CFLAGS)" -C $(patsubst _dir_%, %, $@) INCLUDE_ALL="$(INCLUDE_ALL)"

cromsubdirs: $(patsubst %, _dir_%, $(SUBDIRS))
$(patsubst %, _dir_%, $(SUBDIRS)) : dummy
	$(MAKE) CFLAGS="$(CFLAGS) $(CROM_CFLAGS)" -C $(patsubst _dir_%, %, $@) INCLUDE_ALL="$(INCLUDE_ALL)"

2blsubdirs: $(patsubst %, _dir_%, boot_rom)
$(patsubst %, _dir_%, boot_rom) : dummy
	$(MAKE) CFLAGS="$(2BL_CFLAGS) $(INCLUDE)" -C $(patsubst _dir_%, %, $@) INCLUDE_ALL="$(INCLUDE_ALL)"

dummy:

# Test parts of the firmware on this computer
test: scriptchecker
	@$(MAKE) --no-print-directory CFLAGS="$(CFLAGS) $(CROM_CFLAGS)" -C pc_tools/tests
	bin/scriptChecker pc_tools/scriptChecker/good.script
	for script in example_scripts/*.script; do bin/scriptChecker $$script || exit 1; done
	bin/scriptChecker pc_tools/scriptChecker/bad.script | diff pc_tools/scriptChecker/bad.expected -

clean:
	find . \( -name '*.[oas]' -o -name core -o -name '.*.flags' \) -type f -delete
	rm -rf $(TOPDIR)/obj/tests*
	rm -f $(TOPDIR)/obj/*.gz
	rm -f $(TOPDIR)/obj/*.bin
	rm -f $(TOPDIR)/obj/*.elf
	rm -f $(TOPDIR)/obj/*.map
	rm -f $(TOPDIR)/obj/*.xbe
	rm -f $(TOPDIR)/output/*.bin
	rm -f $(TOPDIR)/output/*.xbe
	rm -f $(TOPDIR)/bin/imagebld*
	rm -f $(TOPDIR)/bin/crcbin*
	rm -f $(TOPDIR)/bin/scriptChecker*
	rm -f $(TOPDIR)/bin/makefsdata
	rm -f $(TOPDIR)/$(LWIPFOLDER)/src/apps/http/fsdata.c
	mkdir -p $(TOPDIR)/output
	mkdir -p $(TOPDIR)/obj
	mkdir -p $(TOPDIR)/bin
	$(MAKE) -C $(TOPDIR)/xbedump clean
	rm -f $(TOPDIR)/out.xbe

obj/image-crom.bin: cromsubdirs
	${LD} -o obj/image-crom.elf ${OBJECTS-CROM} ${LDFLAGS-ROM} -Map $(TOPDIR)/obj/image-crom.map
	${OBJCOPY} --output-target=binary --strip-all obj/image-crom.elf $@

xromwell.xbe: xbeboot
	${LD} -o $(TOPDIR)/obj/xbeboot.elf ${OBJECTS-XBE} ${LDFLAGS-XBEBOOT}
	${OBJCOPY} --output-target=binary --strip-all $(TOPDIR)/obj/xbeboot.elf $(TOPDIR)/obj/xbeboot.xbe

xbeboot:
	$(CC) ${CFLAGS} -c -o ${OBJECTS-XBE} boot_xbe/xbeboot.S

cromwell.bin: cromsubdirs 2blsubdirs
	${LD} -o $(TOPDIR)/obj/2lbimage.elf ${OBJECTS-ROMBOOT} ${LDFLAGS-ROMBOOT} -Map $(TOPDIR)/obj/2lbimage.map
	${OBJCOPY} --output-target=binary --strip-all $(TOPDIR)/obj/2lbimage.elf $(TOPDIR)/obj/2blimage.bin

# This is a local executable, so don't use a cross compiler...
bin/xbedump:
	$(MAKE) -C $(TOPDIR)/xbedump
	cp $(TOPDIR)/xbedump/xbe $(TOPDIR)/bin/xbedump

# Same here
bin/imagebld:
	gcc $(INCLUDE_ALL) -Ilib/crypt -o bin/sha1.o -c lib/crypt/sha1.c
	gcc $(INCLUDE_ALL) -Ilib/crypt -o bin/md5.o -c lib/crypt/md5.c
	gcc $(INCLUDE_ALL) -Ilib/crypt -o bin/imagebld.o -c pc_tools/imagebld/imagebld.c
	gcc $(INCLUDE_ALL) -o bin/imagebld bin/imagebld.o bin/sha1.o bin/md5.o

# Same here
crcbin:
	gcc -o bin/crcbin.o -c pc_tools/crcbin/crcbin.c
	gcc -o bin/crc32.o -c lib/misc/crc32.c
	gcc -o bin/crcbin bin/crcbin.o bin/crc32.o

# Finds mistakes in a script: bin/scriptChecker file.script
SCRIPTCHECKER := pc_tools/scriptChecker/scriptChecker.c pc_tools/scriptChecker/functionsAccessor.c xblast/scriptEngine/xblastScriptEngine.c
scriptchecker:
	mkdir -p bin
	gcc -g -Wall -Werror -fsanitize=address -DSCRIPTCHECKER -Ipc_tools/scriptChecker -idirafter include -o bin/scriptChecker $(SCRIPTCHECKER)

# Only finished files go to output/
imagecompress: obj/image-crom.bin bin/imagebld xromwell.xbe
	cp obj/image-crom.bin obj/c
	gzip -9 obj/c
	bin/imagebld -xbe obj/xbeboot.xbe obj/image-crom.bin
	mv obj/xbeboot.xbe output/XBlast\ OS.xbe

habibi: imagecompress bin/xbedump
	bin/xbedump $(TOPDIR)/output/XBlast\ OS.xbe -habibi
	mv $(TOPDIR)/out.xbe $(TOPDIR)/output/XBlast\ OS\ habibi.xbe

256KBBinGen: imagecompress crcbin cromwell.bin
	bin/imagebld -rom obj/2blimage.bin obj/c.gz obj/XBlast\ OS.bin
	bin/crcbin obj/XBlast\ OS.bin obj/XBlast\ OS.bin
	mv obj/XBlast\ OS.bin output/XBlast\ OS.bin

makefsdata: clean
	gcc -I"$(TOPDIR)/$(LWIPFOLDER)" -I"$(TOPDIR)/$(LWIPFOLDER)/src/include" -I"$(TOPDIR)" -Og -Wall -c -o "obj/makefsdata.o" "$(TOPDIR)/$(LWIPFOLDER)/src/apps/http/makefsdata/makefsdata.c"
	gcc -o bin/makefsdata obj/makefsdata.o
	bin/makefsdata "$(TOPDIR)/$(LWIPFOLDER)/src/apps/http/fs" -e -nossi
	mv fsdata.c "$(TOPDIR)/$(LWIPFOLDER)/src/apps/http/fsdata.c"
