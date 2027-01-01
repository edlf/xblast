// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef MODCHIPREGISTERS_H_
#define MODCHIPREGISTERS_H_

#include <stdbool.h>
#include <stdint.h>

// The registers of the modchips, on the I/O ports of the LPC bus. Some names aren't used, they are here to know what the
// hardware can do. The ones of the XBlast Lite are also in "docs/XBlastMod register map.xlsx".

// ---- XBlast Lite and Aladdin XT ----

// Write: selects the flash bank. Values are the BNK... below, made of these bits.
#define XBLAST_CONTROL 0xF70Fu
#define OSBNKCTRLBIT   0x80u // Use the flash of the modchip, with the bank of the last 2 bits
#define OSKILLMOD      0x20u // Completely mute modchip until a power cycle
#define TSOPA19CTRLBIT 0x10u // Drive the A19 line of the TSOP
#define TSOPA19VALUE   0x08u // What to drive it to: the bank of a split TSOP
#define OSGROUNDD0     0x04u // Ground D0 of the TSOP. Set for all the banks of the modchip.
#define OSBNKSW1       0x02u // iSW1 and iSW2: the bank of the modchip
#define OSBNKSW2       0x01u

// Banks of the TSOP
#define BNKFULLTSOP   0x00u
#define BNKTSOPSPLIT0 TSOPA19CTRLBIT
#define BNKTSOPSPLIT1 (TSOPA19CTRLBIT | TSOPA19VALUE)
// Banks of the modchip
#define BNK512 (OSBNKCTRLBIT | OSGROUNDD0)
#define BNK256 (OSBNKCTRLBIT | OSGROUNDD0 | OSBNKSW1)
#define BNKOS  (OSBNKCTRLBIT | OSGROUNDD0 | OSBNKSW1 | OSBNKSW2)

// Read and write: the pins of an XBlast Lite. GPO are outputs, GPI are inputs.
#define XBLAST_IO      0xF70Du
#define IO_GPO3        0x80u // GPO3 and GPO2 only work when the bank is BNKOS
#define IO_GPO2        0x40u
#define IO_GPO1        0x20u
#define IO_GPO0        0x10u
#define IO_GPI1        0x08u // Read only
#define IO_GPI0        0x04u // Read only
#define IO_A19_CONTROL 0x02u // Read only: it drives the A19 line of the TSOP
#define IO_ENABLE_5V   0x01u // Power of the LCD

// These two are the same as on a Xodus Chameleon, so that Evolution-X can use the modchip.
#define XODUS_CONTROL 0x00FFu
// Bits to write
#define XODUS_LATCH 0x40 // The last 2 bits are ignored without it
#define KILL_MOD    0x20 // Completely mute modchip until a power cycle
#define GROUNDA15   0x08 // Ground A15 of the TSOP
#define GROUNDD0    0x04 // Ground D0 of the TSOP
#define RELEASED0   0x00 // Grounds nothing, and doesn't change A19
// Values that Evolution-X writes to change bank. D0 has to be set, except for the full TSOP.
#define XODUSFULLTSOP 0x40
#define XODUSBNK0TSOP 0x45
#define XODUSBNK1TSOP 0x47
#define XODUSBNK0MOD  0x44
#define XODUSBNK1MOD  0x46
// Bits to read
#define READISW2VALUE  0x40
#define READA19CTRL    0x20
#define READISW1VALUE  0x10 // Or A19, if it's driven
#define READCHAMMODE   0x0C // Evolution-X finds out the mode with these 2 bits
#define READCHAMMODE0  0x08 // 0 if A19 is driven
#define READCHAMMODE1  0x04
#define READA15CONTROL 0x02
#define READA19VALUE   0x01 // The register map says that it's a switch, iSW1

// Read: always 0xAA, unless something changes the port of the 2 switches.
#define XODUS_ID        0x00FEu
#define MODCHIP_ID_CHAM 0xAAu
#define READPSW1        0x80
#define READPSW2        0x20

// ---- LCD of XBlast Lite and SmartXX ----

#define LCD_DATA 0xF700u
#define LCD_BL   0xF701u // Write: backlight. Read: MODCHIP_ID_REG
#define LCD_CT   0xF703u // Contrast

// ---- SmartXX ----

#define SMARTXX_FLASH_WRITEPROTECT 0xF704

// ---- Xecuter 3 ----

// Only for the LCD
#define X3_DISP_O_LIGHT   0xF503u
#define X3_DISP_O_DAT     0xF504u
#define X3_DISP_O_CMD     0xF505u
#define X3_DISP_O_DIR_DAT 0xF506u
#define X3_DISP_O_DIR_CMD 0xF507u

// ---- Xenium ----

#define XENIUM_LED            0x00EEu // Write: bit0=red, bit1=green, bit2=blue
#define XENIUM_LED_READ_VALUE 0x55u
#define XENIUM_CONTROL        0x00EFu // Lower half is the flash bank. It keeps its value when the console reboots.

// ---- Modxo ----

// Firmware for the Raspberry Pi Pico and similar boards. The flash chip can't be written with the usual commands: a sector
// of 4KB is erased with one register, or written with another one once its content was written to the bank.
#define MODXO_BANK      0xDEAAu // The last 2 bits are the size: 256KB, 512KB, 1MB or no bank. The others count the banks of this size.
#define MODXO_BANK_TSOP 0xC0u   // No bank, the modchip goes silent. Other values are kept when the console reboots.
#define MODXO_SIZE      0xDEABu // Read only: size of the flash, in MB
#define MODXO_ERASE     0xDEACu // Write: 'D', 'I', 'E', and the sector in the bank. Read: not 0 until it's done.
#define MODXO_WRITE     0xDEAEu // Write: the sector in the bank. Read: not 0 until it's done.
#define MODXO_ID        0xDEADu // Read only
#define MODXO_ID_VALUE  0xAFu
// Write only, the modchip can hang if they are read. See ModxoLCD.c.
#define MODXO_LCD_COMMAND 0xDEA8u // For the modchip itself
#define MODXO_LCD_DATA    0xDEA9u // Goes to the display

// ---- Which modchip it is ----

// Read: ID of the modchip. These used to be called SYSCON_REG and SYSCON_ID_...
#define MODCHIP_ID_REG            0xF701u
#define MODCHIP_ID_V1             0x15u // XBlast Lite. The lower half is the one of a SmartXX OPX, the upper half is different.
#define MODCHIP_ID_V1_PRE_EDITION 0x55u // The "Pre-Edition" of the XBlast Lite V1
#define MODCHIP_ID_XT             0x11u // Aladdin XT Diamond mod
#define MODCHIP_ID_XX1            0xF1u // SmartXX
#define MODCHIP_ID_XX2            0xF2u
#define MODCHIP_ID_XXOPX          0xF5u
#define MODCHIP_ID_XX3            0xF8u

// Not from the register, only used by XBlast OS
#define MODCHIP_ID_UNKNOWN 0x00u
#define MODCHIP_ID_X3      0x2Au
#define MODCHIP_ID_XT_TSOP 0x1011u // The modchip is there, but we booted from the TSOP
#define MODCHIP_ID_V1_TSOP 0x1015u
#define MODCHIP_ID_XENIUM  0x2055u
#define MODCHIP_ID_MODXO   0x20AFu

// Flash chips of other modchips: manufacturer, then device
#define FLASH_ID_XECUTER3 0x01ADu
#define FLASH_ID_XECUTER2 0x01D5u
#define FLASH_ID_XENIUM   0x01C4u

// ---- Flash banks of all the modchips ----

#define NOBNKID 0xFF

// Xenium user banks. The lower half is the value of its register.
#define XENIUM_BANK_FLAG 0x90u

// Modxo user banks, counted from 1: up to 16, 8 and 4 of them. The modchip has other values, see Modxo.c.
#define MODXO_256KB_BANK(number) (0xA0u + (number) - 1)
#define MODXO_512KB_BANK(number) (0xB0u + (number) - 1)
#define MODXO_1MB_BANK(number)   (0xB8u + (number) - 1)

typedef enum {
    FlashBank_OSBank         = BNKOS,
    FlashBank_512Bank        = BNK512,
    FlashBank_256Bank        = BNK256,
    FlashBank_FullTSOPBank   = BNKFULLTSOP,
    FlashBank_SplitTSOP0Bank = BNKTSOPSPLIT0,
    FlashBank_SplitTSOP1Bank = BNKTSOPSPLIT1,
    FlashBank_XeniumMain     = XENIUM_BANK_FLAG | 0x1u, // Starts when the console is turned on
    FlashBank_Xenium512Bank3 = XENIUM_BANK_FLAG | 0x2u, // The rest of XeniumOS, see Xenium_getUserBankCount()
    FlashBank_Xenium256Bank1 = XENIUM_BANK_FLAG | 0x3u,
    FlashBank_Xenium256Bank2 = XENIUM_BANK_FLAG | 0x4u,
    FlashBank_Xenium256Bank3 = XENIUM_BANK_FLAG | 0x5u,
    FlashBank_Xenium256Bank4 = XENIUM_BANK_FLAG | 0x6u,
    FlashBank_Xenium512Bank1 = XENIUM_BANK_FLAG | 0x7u,
    FlashBank_Xenium512Bank2 = XENIUM_BANK_FLAG | 0x8u,
    FlashBank_Xenium1MBBank  = XENIUM_BANK_FLAG | 0x9u,
    FlashBank_XeniumRecovery = XENIUM_BANK_FLAG | 0xAu, // Same, with the recovery switch
    FlashBank_ModxoMain      = 0xBFu,                   // Starts when the console is turned on
    FlashBank_NoBank         = NOBNKID
} FlashBank;

// Also true for OSKILLMOD, the console starts from the TSOP then. The banks of the modchips start at 0x84.
static inline bool isTSOPBank(uint8_t bank) {
    return bank < 0x50;
}

#endif
