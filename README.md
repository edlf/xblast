# README #


## Important
This version builds with newer gcc versions, and has some fixes from Cromwell and many fixes and features of its own. They're listed in the [changelog](docs/CHANGELOG).


### Notes
* LBA48 support, can format big HDDs (takes a while). The partition table is also saved at the end of the drive, where BIOSes with the Titan patch look for it
* Enabled keyboard support. Arrows: move, Enter/A: A, Esc/Backspace/B: B, X/Space: X, Y/Tab: Y, K: Black, W: White, PgUp/PgDn: triggers, Home/End: first/last item of a menu, F1/S: Start, F2/Esc: Back. Text can be typed where the on-screen keyboard is shown (US layout): Enter confirms, Esc cancels
* Enabled DVD playback remote support. Arrows: move, Select: A, Back: B and Back, Info: X, Play: Start
* Shows a starfield screen saver after 5 minutes without input. The first button or key only ends it. It never starts during the boot countdown or while a progress bar is shown. It can be turned off in the system settings
* Sends YUV over the GPU bus to match stock behavior. This fixes the funky colors with digital hdmi mods
* Uses [arith64](https://github.com/glitchub/arith64/) to get around gcc shenanigans


## Original Readme

This is the code repository for the XBlast's Xbox Legal "OS".

It is a replacement firmware or "BIOS" to run on the Original Xbox video game console. It also serves as software control interface for the "Xblast" line of modding devices for Xbox.

This code is based on the excellent Gentoox Loader software which is based on Cromwell.
#### This software contains no copyrighted code ####
#### This software cannot circumvent security mechanism of an Xbox console ####

## RAM testing

The full RAM test and separate tests for the upper RAM of 128MB and 256MB consoles are in the Diagnostics menu. There is also a special **RAMTESTER** version of the BIOS which checks the original 4 RAM chips in either a `Stock` machine or an Xbox with `256Mbit` memory.

### RAMTESTER version

It isn't in the releases, build it with one of these commands and flash `output/XBlast OS.bin`:

* `make BUILD_RAMTEST=1 RAMTEST_256MB=0`: for `Stock` memory
* `make BUILD_RAMTEST=1`: for `256Mbit` memory

Press power button to start the test. Press eject to launch Xblast OS as usual.

There is no video output - the test result is seen on the LED.

If the Xbox reboots 3 times and then the LEDs blink red and green, then suspect RAM bank 1.

If the Xbox shuts off super quickly (LEDs don't light, fan twitches) then you probably have a short circuit.

LED codes:

* Test completed, no failures = green blinking
* RAM bank 1 test stuck = orange blinking
* RAM bank 2 test stuck = red, off, green, off
* RAM bank 3 test stuck = red and green slow
* RAM bank 4 test stuck = orange and green fast
* RAM bank 1 failed = LEDs off
* RAM bank 2 failed = red blinking
* RAM bank 3 failed = red, orange, off
* RAM bank 4 failed = red, green, orange, off

RAM chip bank locations can be found [here](docs/RAM%20locations/Stock%20memory%20chip%20locations.jpg).

### Full RAM test

Diagnostics menu, `Full RAM test (needs reboot to exit)`. Tests all of the RAM that was detected, including the part Xblast OS runs from. Xblast OS is gone once it starts, so controllers do not work and the only way out is a reboot. Unsaved settings are saved first.

It keeps running until stopped, which helps with RAM that only fails now and then. Press eject to reboot or power to turn the console off.

* LED blinking orange = first pass is still running
* LED green = at least one pass completed, no errors
* LED red = errors found

Errors are counted for each chip and each 64MB.

If the RAM is too bad for Xblast OS to boot, use the RAMTESTER version instead.

### 128MB and 256MB tests

These are the normal tests available via the Diagnostics menu in Xblast OS. They check only the upper RAM and run even if it was not detected, so use them to check a RAM upgrade. `No answer, got the lower RAM` means nothing at all responded for that chip. RAM chip bank locations can be found [here](docs/RAM%20locations/Extended%20memory%20chip%20locations.jpg).

### Required setup to build ###

x86 or x86_64 Linux system with gcc installed

ia32 compatibility layer packages must also be installed on x86_64 systems (on Debian and Ubuntu: `sudo apt install gcc-multilib`). Without them the build stops with "bits/libc-header-start.h: No such file or directory"

`xz` compresses the finished image. Most systems already have it (on Debian and Ubuntu it's in `xz-utils`).

Currently building successfully with gcc-15.

Windows users can use WSL.

### Building ###

Run `make`. The finished files are in `output/`:

* `XBlast OS.xbe`: starts on an already modded Xbox
* `XBlast OS habibi.xbe`: the same, signed with the habibi key
* `XBlast OS.bin`: 256KB BIOS image to flash

Then `scripts/makeXeniumImage.sh` makes `XBlast OS 2MB.bin`, an image of the whole chip of a Xenium or OpenXenium for "Write a Raw 2MB Flash Dump" of [Xenium-Tools](https://github.com/Ryzee119/Xenium-Tools). XBlast OS is in the main and recovery banks, the user banks are empty. It replaces everything on the chip, also the other BIOSes and the EEPROM backup, so dump the flash first.

Only what changed is compiled again, also after changing options like `DEBUG=1`. `make -j4` is faster, `make clean` starts over.

### Debug messages ###

`make DEBUG=1` builds the developer version. It sends the messages that are turned on in `xblast/modchip/xblastDebug.h`:

* To a serial port, if there is a Super I/O chip on the LPC bus: 115200 baud, 8N1. Modxo has one while the terminal is open on the PC, so open it before turning the console on
* If there isn't, to the SPI pins of an XBlast Lite, for the Arduino in `Arduino_debugger`. `DEBUG_FORCE_ARDUINO` in the same file always uses these

### Tests ###

`make test` runs parts of the code on the PC, with a fake Xbox, hard drive and flash chip: FATX, IDE, EEPROM, settings, scripts, flashing, unpacking the XBE, the on-screen keyboard, USB devices, network, FTP, LCD, Xenium, Modxo and all the menus. Use `make test DEBUG=1` for the developer version. They're in `pc_tools/tests` and need nothing more than the build does.

Startup, switching TSOP banks and anything else that needs the real hardware isn't covered. The fake flash chip understands the commands of 29xxx and 28xxx chips, but not their timing.

### Simulator ###

`make simulator`, then `bin/simulator`. Shows XBlast OS in a window on the PC, to look at the menus without a console. It's the real code, with a simulated Xbox and modchip below it. SDL2 is needed (on Debian and Ubuntu: `sudo apt install libsdl2-dev`).

* `bin/simulator --modchip xenium --revision 1.6` is another modchip and Xbox. `bin/simulator --help` lists all the options
* The keys are the same as on a USB keyboard, see above. F12 saves the picture. The text of the LCD and the front LED are below the picture
* The settings, the EEPROM, the flash chips and the hard drive are files in `output/simulator`, so nothing can break. `--new` starts again without them. The new hard drive has a few scripts in `C:\XBlast\scripts` and BIOS files for flashing in `E:\BIOS`, they aren't real ones
* `make simulator DEBUG=1` is the developer version. The debug messages that are turned on in `xblast/modchip/xblastDebug.h` go to the terminal
* Memory problems and undefined behavior end it, with a message in the terminal
* `bin/simulator --keys "Down,Return,F12"` presses keys by itself

There are no controllers, USB drives, discs, RAM tests or network connections, and rebooting always starts XBlast OS again. Problems with the real hardware, the video output or the timing don't show up here.

### PC tools ###

* Script checker: `make scriptchecker`, then `bin/scriptChecker file.script`. Lists the mistakes in a script with their line number. The commands are in the [guide for scripts](docs/Scripts.md), and more examples in `docs/example_scripts`
* X-code decoder: `make xdecoder`, then `bin/xdecoder bios.bin`. Lists the X-codes of a 256KB BIOS in `bios_xcode.txt`, with the macros of `boot_rom/2bBootStartup.S`

### Who do I talk to? ###

* Prehistoricman on OGXbox/xbox-scene forums
* bennydiamond on AssemblerGames forums
* psyko_chewbacca on XBMC4Xbox forums


### Implemented features ###

This project is available in both "BIOS" and "XBE"(Xbox executable) form. The features for the 2 versions are not all the same. Generally speaking, the XBE version contains fewer features.

Also note that this software can detect if a firmware replacement device is inserted onto the LPC port. Certain options specifically related to XBlast Mod will not be available if the proper hardware is not detected. However, HD44780 LCD output is supported on the whole range of SmartXX devices, on Xecuter 3(CE) and on Modxo. The flash banks of Xenium, OpenXenium and Modxo modchips are supported too, see below.

Notable features available on both versions are:

* Change video settings (includes DVD,Game and Video region).
* 128MB and 256MB RAM tester
* Reset user settings in Xbox EEPROM
* Edit the serial number, MAC address, HDD key and online key in the Xbox EEPROM. Connected drives that are locked get the new HDD key, any other drive stays locked with the old one
* Flash LPC/TSOP with image from HDD/CD/HTTP (limited to current bank on modchips other than XBlast, Xenium and Modxo). Images can be anywhere on C:, E:, F: or G:
* Save the BIOS in LPC/TSOP flash to `\XBlast\bios` or any other folder of the hard drive or a USB drive (limited to current bank on modchips other than XBlast, Xenium and Modxo)
* Save the EEPROM to `\XBlast\eeproms` or any other folder, restore it from a file anywhere on C:, E:, F: or G:
* Run a script, or save it to flash, from a file anywhere on C:, E:, F: or G:
* Copy, move and delete files and folders. Same buttons as UnleashX: LT/RT (or Left/Right): panel, A: open, X: select, Black: invert the selection, Start/White: options, B: up. The left stick (or PgUp/PgDn) moves a page at a time. It never replaces an existing file
* Support for Xbox memory units and USB drives. Supports FATX, FAT32/16/12 and exFAT (MBR/GPT/no partition table)
* Access the HDD and USB drives over FTP. It only runs while its screen is open, and uses the usual user name and password (`xbox` and `xbox`). FTP isn't encrypted, only use it on a network you trust. Up to 4 connections at once, for clients that browse and transfer several files at the same time.
* Load the settings from `C:\XBlast\xblast.cfg`. There is an [example](xblast.cfg) with all of them
* Lock/Unlock HDD, Display HDD info, format drives (64KB clusters supported)
* Unlock a drive locked with a key that isn't in the EEPROM by reading its password with vendor-specific commands, for Western Digital and the ST310014A/ST310211A Seagate drives. Tried automatically when the normal unlock fails, before the master passwords
* Boot a bank in safe mode with X instead of A, as in PrometheOS. It only asks the BIOS for it, with a bit in the SMC (0x20 in register 0x1B). A BIOS without support for it starts as usual
* LCD output supported on all SmartXX/Xecuter3, XBlast mod and Modxo

Notable features only available in BIOS version

* Save OS settings and backup eeprom to flash (not supported on SmartXX). With an XBlast mod, the XBE version can do it too

Notable features only available in XBE version

* Exit XBlast (fast reboot into the BIOS, skips the boot animation)

Notable features only available on XBlast mod

* Control multiple flash banks. Bank0 and bank1 can also be erased, from the flash menu
* Custom names for flash banks(outputs on LCD too)
* Quickboot bank(bypass OS)
* TSOP control for multiple BIOS banks (Xbox 1.0/1.1 only).

Notable features on Xenium and OpenXenium

* Boot, flash, save and erase the user banks: 4x 256KB, 2x 512KB or 1MB. They share the same 1MB of flash, so flashing or erasing one also changes the others at the same place.
* With PrometheOS 1.3 to 1.6, the boot menu shows the banks that are in its list, with their names. What XBlast OS flashes and erases is updated there, and a BIOS gets the name of its file. A BIOS that was flashed by something else, or by an older version of XBlast OS, has to be flashed again to be in the list
* Otherwise, the boot menu shows the banks that seem to have a complete BIOS, which takes longer to check. The names given in XeniumOS are shown too, but its settings are only read. Same thing for newer versions of PrometheOS
* A user bank with XBlast OS is always in the boot menu, even if it's the one that is running or if the list of PrometheOS doesn't have it
* Boot the onboard BIOS
* From the main bank, settings are saved in flash. From a user bank or the recovery bank, they're only read from `C:\XBlast\xblast.cfg` at startup, and Quickboot, the EEPROM backup and scripts in flash aren't available
* RGB LED follows the front LED color

To use the BIOS version, flash `XBlast OS.bin` to a 256KB user bank and start it from XeniumOS or PrometheOS. From there, or from the XBE, the flash menu can also flash it to:

* The main bank, which starts when the console is turned on. XBlast OS then starts instead of XeniumOS or PrometheOS
* The recovery bank, which starts with the recovery switch. XeniumOS and PrometheOS also have a part of their files there, and may stop working. Their settings, the list of banks and the EEPROM backup at the end of this bank are kept

Only images of XBlast OS are accepted for these two, so save them first with "Dump BIOS to HDD/USB". Getting XeniumOS or PrometheOS back needs their own tools. XBlast OS writes nothing else out of the user banks, except for the list of banks of PrometheOS. The LCD isn't supported. This was written from the source code of OpenXenium and mostly tested with a fake chip so far.

Notable features on Modxo

* Boot, flash, save and erase the user banks. They are where PrometheOS has its own, from the second MB of the flash chip: 4x 256KB, 2x 512KB or 1MB with 2MB of flash, twice as many with 4MB, 3 times with 8MB and 4 times with 16MB. As on a Xenium, they share the same flash
* The list of banks of PrometheOS (1.4 to 1.6) is used and updated as on a Xenium. Without it, the boot menu shows the banks that seem to have a complete BIOS
* Boot the onboard BIOS. The modchip is off until the console is turned off and on again
* From the main bank, settings are saved in flash. From a user bank, it's the same as on a Xenium
* LCD with I2C, see below

The BIOS version can be flashed to the main bank, which starts when the console is turned on, over USB (at 0x40000) or from the flash menu. It then starts instead of PrometheOS or your BIOS. XBlast OS writes nothing else out of the user banks, except for the list of banks of PrometheOS. The first 256KB of the flash chip, where the firmware of the modchip is, are never written: if something goes wrong, another BIOS can be flashed over USB. The RGB LEDs of the modchip aren't supported yet. This was written from the source code of Modxo and only tested with a fake one so far.

To use an LCD on a Modxo, choose its type and its I2C address in the LCD settings, then enable it:

* HD44780 or KS0073: a display with an I2C adapter (PCF8574 or PCF8574A) on its back, nearly always at 0x27 or 0x3F. PrometheOS calls it LCDXXXX. Its backlight can only be on (from 1%) or off, and its contrast is set with the screw of the adapter
* US2066: an OLED display with 4 lines of 20 characters, at 0x3C or 0x3D. PrometheOS calls it HD44780. It has a contrast (try 80%), but no backlight

There is no message when nothing is connected at that address, the modchip doesn't tell. Displays connected with SPI aren't supported.

