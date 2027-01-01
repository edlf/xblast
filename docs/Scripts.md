# Scripts

A script is a text file with commands for XBlast OS. It can change the LED and the fan, write on the LCD, use the pins of an XBlast mod or start a bank.

More examples are in [example_scripts](example_scripts). `make scriptchecker`, then `bin/scriptChecker file.script` finds mistakes before you copy a script to the console. `make test` checks the examples on this page too.

## Example

Every press of A changes the color of the LED. B ends the script.

```script
VAR button
VAR color = 0

$loop
button = XPAD()
IF(button == xpadB)
    END
ENDIF
IF(button == xpadA)
    color = color + 1
    color = color % 3
ENDIF

IF(color == 0)
    LED("gggg")
ENDIF
IF(color == 1)
    LED("oooo")
ENDIF
IF(color == 2)
    LED("rrrr") # Four times red, so it doesn't blink
ENDIF
WAIT(50)
GOTO loop
```

## Running a script

* From the menu: `Scripts`, then `Run script from HDD/USB`. The file can be anywhere, up to 64KB.
* When XBlast OS starts: save it with `Save script to flash`, then turn on `Enable Boot script`. If the settings aren't kept in flash, it's `C:\XBlast\scripts\boot.script` and `runbootscript=Yes` in [xblast.cfg](../xblast.cfg) instead.
* Before a bank starts: put it in `C:\XBlast\scripts\bank.script`, then turn on `Enable Bank script`, or use `runbankscript=Yes` in xblast.cfg. The bank starts when the script ends.

About 3KB fit in flash, without counting comments, empty lines and spaces.

To stop a script, press both triggers, White and Start at the same time. This doesn't work during a `WAIT`.

## Rules

* One command per line. Capital letters matter: `WAIT` is a command, `wait` isn't.
* `#` starts a comment, except inside a text.
* Spaces, tabs and empty lines don't matter, except for spaces inside a text.
* A line can have up to 99 characters, without comments and spaces.
* A mistake usually ends the script without a message. Use the script checker to find it.

### Variables

`VAR name` or `VAR name = value` makes a new one. Without a value it's 0. Making it again does nothing, so it keeps its value. Don't start its name with a digit, `VAR` or `GOTO`.

Variables are whole numbers. Numbers can be negative, or hexadecimal such as `0x1F`. Don't write zeros in front of a number.

A line can have one calculation, `+`, `-`, `*`, `/`, `%` (rest of a division), `<<` or `>>` (shift bits left or right):

```script
VAR total = 10
VAR half
half = total / 2
total = total + half
```

Dividing by 0 ends the script.

### IF

Compares two values with `==`, `!=`, `<`, `>`, `<=` or `>=`. Calculations have to be done before it. `ELSE` is optional, `ENDIF` isn't. There can be another `IF` inside.

```script
VAR speed = 50
IF(speed >= 40)
    FAN(speed)
ELSE
    FAN(40)
ENDIF
```

### GOTO

`$name` alone on a line is a label. `GOTO name` continues from there. This is how to repeat something:

```script
VAR count = 0
$again
LED("rxrx")
WAIT(1000)
LED("gxgx")
WAIT(1000)
count = count + 1
IF(count < 5)
    GOTO again
ENDIF
```

`END` ends the script. It isn't needed on the last line.

## Commands

Values can be numbers or variables. The text of `LCDW` has to be written in the command, it can't be a variable.

| Command | What it does |
| --- | --- |
| `WAIT(1000)` | Waits, in milliseconds |
| `LED("rgox")` | Front LED. 4 letters that are shown one after the other: `r` red, `g` green, `o` orange, `x` off |
| `FAN(50)` | Fan speed in percent, 10 to 100. Anything else is ignored |
| `BOOT(BNK512)` | Starts a bank, see below |
| `button = XPAD()` | Which button was pressed, see below. 0 if none |
| `button = XPAD(xpadA)` | The same for only one button |

### LCD

The first line is 0. Except for `LCDP`, these only work while the LCD is on.

| Command | What it does |
| --- | --- |
| `LCDW(0, "Hello")` | Writes a text on a line, and clears the rest of it |
| `LCDW(0, "Hello", 3)` | Only writes the first 3 characters |
| `LCDC(0)` | Clears a line |
| `LCDR()` | Clears the LCD |
| `LCDB(80)` | Backlight in percent, 0 to 100 |
| `LCDP(1)` | Turns the LCD on, or off with 0. This also changes `Enable LCD` in the settings |

### Pins of an XBlast mod

There are 4 outputs, GPO 0 to 3, and 2 inputs, GPI 0 and 1.

| Command | What it does |
| --- | --- |
| `pin = GPI(0)` | Reads GPI 0. `GPI(1)` reads GPI 1. The result is 0 or 1 |
| `GPO(pins, value)` | Changes outputs. In both numbers, GPO 0 is 1, GPO 1 is 2, GPO 2 is 4 and GPO 3 is 8. Add them to use several |
| `SPIW(0xAA)` | Sends 8 bits with SPI, the highest one first. GPO 0 is the data and GPO 1 the clock |
| `data = SPIR()` | Receives 8 bits with SPI. GPI 1 is the data and GPO 1 the clock |

`GPO(3, 2)` changes GPO 0 and GPO 1 (1 + 2): GPO 1 goes to 1 and GPO 0 to 0. For SPI, select the device with a `GPO` before and after, for example `GPO(4, 0)` and `GPO(4, 4)` if it's on GPO 2.

## Names that already exist

### Buttons

`xpadA`, `xpadB`, `xpadX`, `xpadY`, `xpadBl` (Black) and `xpadW` (White). A USB keyboard and the DVD remote work too. Each press is only reported once, even if the button is held.

### Banks

* XBlast mod: `BNK512`, `BNK256`, and `BNKTSOPSPLIT0` and `BNKTSOPSPLIT1` if the TSOP is split
* Xenium: `BNKXENIUM256_1` to `BNKXENIUM256_4`, `BNKXENIUM512_1` to `BNKXENIUM512_3` and `BNKXENIUM1MB`. `BNKXENIUM512_3` is only there if XBlast OS runs from the main bank
* Modxo: `BNKMODXO256_1` to `BNKMODXO256_16`, `BNKMODXO512_1` to `BNKMODXO512_8` and `BNKMODXO1MB_1` to `BNKMODXO1MB_4`. Smaller flash chips have less of them
* All of them: `BNKFULLTSOP` for the BIOS of the console, and `BNKOS` for XBlast OS

### _param0

In a bank script, this is the bank that is about to start. `VAR _param0` at the top doesn't change it, but the script then also works from the menu and in the script checker, where it's 0.

```script
# C:\XBlast\scripts\bank.script: a faster fan for one of the banks
VAR _param0
IF(_param0 == BNK256)
    FAN(60)
ELSE
    FAN(30)
ENDIF
```
