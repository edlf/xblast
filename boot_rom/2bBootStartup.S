// SPDX-License-Identifier: GPL-2.0-or-later

/*
 *
 *  BIOS ROM Startup Assembler
 *  (C)2002 Andy, Michael, Paul, Steve
 * Original top and bottom ROM code by Steve from an idea by Michael
 * -- NOTE: Comment removed, the top / bottom Code changed to turnaround code.
 */

/*
    Rewritten from Original .bin linking to compiler system by Lehner Franz (franz@caos.at)
    Rewritten to Dual Boot concept for 2BL loading
    New written CPU Inits by Lehner Franz (franz@caos.at)
    Written New Working Xcodes + Xcode compiler by Lehner Franz (franz@caos.at)
    Focus support by Lehner Franz (franz@caos.at)
    Xcalibur support by Lehner Franz (franz@caos.at)
*/

#include "conexant.h"
#include "cpu.h"
#include "focus.h"
#include "gpu.h"
#include "i2c.h"
#include "i2cRegisters.h"
#include "pci.h"
#include "PciSetup.h"

// GPU and PCI registers that are only a number here are not documented anywhere, as far as we know

// The X-codes have the GPU registers at this address, and move them to GPU_BASE at the end
#define EARLY_GPU_BASE    0x0f000000
#define EARLY_GPU(offset) (EARLY_GPU_BASE + (offset))

#define PCI_ADDRESS_PORT 0xcf8
#define PCI_DATA_PORT    0xcfc

#define xcode_peek(val1) .byte 0x2; .long val1 ; .long 0x0 ;
#define xcode_poke(val1,val2) .byte 0x3; .long val1 ; .long val2 ;
#define xcode_pciout(val1,val2) .byte 0x4; .long val1 ; .long val2 ;
#define xcode_pciin_a(val1) .byte 0x5; .long val1 ; .long 0x0 ;

#define xcode_bittoggle(val1,val2) .byte 0x6; .long val1 ; .long val2 ;

#define xcode_ifngoto(val1,val2) .byte 0x8; .long val1 ; .long (9*(val2-1)) ;
#define xcode_ifngoto_label(val1,val2) .byte 0x8; .long val1 ; .long (val2-.-4) ;

#define xcode_outb(val1,val2) .byte 0x11; .long val1 ; .long val2 ;
#define xcode_inb(val1) .byte 0x12; .long val1 ; .long 0x0 ;

#define xcode_poke_a(val1) .byte 0x7; .long 0x3; .long val1 ;
#define xcode_pciout_a(val1) .byte 0x7; .long 0x4; .long val1 ;
#define xcode_outb_a(val1) .byte 0x7; .long 0x11; .long val1 ;

#define xcode_goto(val1) .byte 0x9; .long 0x0; .long (9*(val1-1));
#define xcode_goto_label(val1) .byte 0x9; .long 0x0; .long (val1-.-4);

#define xcode_END(val1) .byte 0xEE; .long val1 ; .long 0x0;

#define SMBUS_UNKNOWN_PORT 0x0000c200 // The SMBus controller has these ports too, what they do isn't known

// For I2C_ADDRESS
#define WRITE_TO(address)  ((address) << 1)
#define READ_FROM(address) (((address) << 1) | I2C_ADDRESS_READ)

// For I2C_CONTROL
#define I2C_START_BYTE (I2C_CONTROL_START | I2C_CONTROL_BYTE)

#define SMBUS_READ_RETRY -4

#define SMB_xcode_Write(addr, value); \
    xcode_outb(I2C_REGISTER, addr); \
    xcode_outb(I2C_DATA, value); \
    xcode_outb(I2C_CONTROL, I2C_START_BYTE); \
    xcode_inb(I2C_STATUS); \
    xcode_ifngoto(I2C_STATUS_DONE,-1); \
    xcode_outb(I2C_STATUS, I2C_STATUS_DONE);

    .code32

    .section .low_rom, "ax"

    .org 0x0
    /* MCPX Magic Values - clock timings*/

    .long 0xff000009 // SmartXX sets this one to 0xff000008 but was originally 0xff000009. SpiderGX has this set to 0xff000003
    .long 0xff000008
    .long 0x2b16d065
    .long 0x3346322d
    .long 0x01010101
    .long 0x08080808
    .long 0x00000801

    .long 0xc8fc7c8a
    .long 0x44290213
    .long 0x90004998
    .long 0x00000000

    .long 0xffffffff
    .long 0xffffffff

    .org 0x40
    .long _start_checksum // This number will be overwritten
                          // With imagebld, but we need a temp value

    .org 0x6c
    .long 0x00000107

    .org 0x70 // MCPX Config Area
    .long 0x0000000f
    .long 0x40004400

    .long 0x12d10070
    .long 0x00000c90

    // The bytecode interpreter begins here
    xcode_pciout(PCI_ADDRESS(BUS_0, DEV_ISA_BRIDGE, 0, ISA_BRIDGE_PM_PORTS), 0x00008001);
    xcode_pciout(PCI_ADDRESS(BUS_0, DEV_ISA_BRIDGE, 0, PCI_BASE_ADDRESS), 0x00008001);
    xcode_pciout(PCI_ADDRESS(BUS_0, DEV_ISA_BRIDGE, 0, PCI_COMMAND), 0x00000003);
    xcode_outb(PM_WATCHDOG_CONTROL, PM_WATCHDOG_HALT);
    xcode_outb(PM_PIN(25), PM_PIN_INPUT);
    xcode_outb(PM_RESUME_ENABLE, PM_RESUME_EXTSMI);
    xcode_pciout(PCI_ADDRESS(BUS_0, DEV_AGP_BRIDGE, 0, 0x4c), 0x00000001); // Unknown
    xcode_pciout(PCI_ADDRESS(BUS_0, DEV_AGP_BRIDGE, 0, PCI_BRIDGE_BUSES), 0x00010100);
    xcode_pciout(PCI_ADDRESS(BUS_0, DEV_HOST_BRIDGE, 0, HOST_BRIDGE_RAM_LIMIT), 0x07ffffff);

    xcode_pciout(PCI_ADDRESS(BUS_0, DEV_AGP_BRIDGE, 0, PCI_BRIDGE_MEMORY), 0x0ff00f00);
    xcode_pciout(PCI_ADDRESS(BUS_0, DEV_AGP_BRIDGE, 0, PCI_BRIDGE_PREFETCH_MEMORY), 0xf7f0f000);
    xcode_pciout(PCI_ADDRESS(BUS_1, DEV_GPU, 0, PCI_BASE_ADDRESS), EARLY_GPU_BASE);
    xcode_pciout(PCI_ADDRESS(BUS_1, DEV_GPU, 0, PCI_BASE_ADDRESS + 4), 0xf0000000);
    xcode_pciout(PCI_ADDRESS(BUS_1, DEV_GPU, 0, PCI_COMMAND), 0x00000007);
    xcode_pciout(PCI_ADDRESS(BUS_0, DEV_AGP_BRIDGE, 0, PCI_COMMAND), 0x00000007);
    // Set up the SM - bus controller
    xcode_pciout(PCI_ADDRESS(BUS_0, DEV_ISA_BRIDGE, FUNCTION_SMBUS, PCI_COMMAND), 0x00000001);
    xcode_pciout(PCI_ADDRESS(BUS_0, DEV_ISA_BRIDGE, FUNCTION_SMBUS, PCI_BASE_ADDRESS + 4), 0x0000c001);
    xcode_pciout(PCI_ADDRESS(BUS_0, DEV_ISA_BRIDGE, FUNCTION_SMBUS, PCI_BASE_ADDRESS + 8), 0x0000c201);
    xcode_goto_label(common_init);

common_init:
    xcode_poke(EARLY_GPU(PBUS_RAM_INTERFACE(0)), 0x07633461);
    xcode_poke(EARLY_GPU(PBUS_RAM_INTERFACE(7)), 0x66660000);
    xcode_peek(EARLY_GPU(PEXTDEV_STRAPS));
    xcode_bittoggle(0x000c0000, 0x00000000);
    xcode_ifngoto_label(0x00000000, common_init_alt1);
    xcode_peek(EARLY_GPU(PEXTDEV_STRAPS));
    xcode_bittoggle(0xe1f3ffff, 0x80000000);
    xcode_poke_a(EARLY_GPU(PEXTDEV_STRAPS));
    xcode_poke(EARLY_GPU(PBUS_RAM_INTERFACE(2)), 0xeeee0000);
    xcode_goto_label(common_init_ending);

common_init_alt1:
    xcode_ifngoto_label(0x000c0000, common_init_alt2);
    xcode_peek(EARLY_GPU(PEXTDEV_STRAPS));
    xcode_bittoggle(0xe1f3ffff, 0x860c0000);
    xcode_poke_a(EARLY_GPU(PEXTDEV_STRAPS));
    xcode_poke(EARLY_GPU(PBUS_RAM_INTERFACE(2)), 0xffff0000);
    xcode_goto_label(common_init_ending);

common_init_alt2:
    xcode_peek(EARLY_GPU(PEXTDEV_STRAPS));
    xcode_bittoggle(0xe1f3ffff, 0x820c0000);
    xcode_poke_a(EARLY_GPU(PEXTDEV_STRAPS));
    xcode_poke(EARLY_GPU(PBUS_RAM_INTERFACE(2)), 0x11110000);

common_init_ending: // Ultimately, all of the above code merge back to here.
    xcode_poke(EARLY_GPU(PBUS_RAM_INTERFACE(9)), 0x00000009);
    xcode_poke(EARLY_GPU(PBUS_RAM_INTERFACE(1)), 0x00000000);
    xcode_poke(EARLY_GPU(PBUS_RAM_INTERFACE(3)), 0x00005866);
    xcode_poke(EARLY_GPU(PBUS_RAM_INTERFACE(5)), 0x0351c858);
    xcode_poke(EARLY_GPU(PBUS_RAM_INTERFACE(6)), 0x30007d67);
    xcode_poke(EARLY_GPU(PBUS_RAM_INTERFACE(10)), 0x00000000);
    xcode_poke(EARLY_GPU(PBUS_RAM_INTERFACE(11)), 0xa0423635);
    xcode_poke(EARLY_GPU(PBUS_RAM_INTERFACE(14)), 0x0c6558c6);
    xcode_poke(EARLY_GPU(PFB_CONFIG_0), 0x03070103);
    xcode_poke(EARLY_GPU(PFB_WBC), 0x11000016);
    xcode_poke(EARLY_GPU(PFB_RAM_CONTROLLER(2)), 0x84848888);
    xcode_poke(EARLY_GPU(PFB_RAM_CONTROLLER(1)), 0xffffcfff);
    xcode_poke(EARLY_GPU(PFB_RAM_CONTROLLER(0)), 0x00000001);
    xcode_poke(EARLY_GPU(PFB_RAM_CONTROLLER(4)), 0x000000df);
    xcode_outb(SMBUS_UNKNOWN_PORT, 0x00000070);

// VIDEO INIT CODE
/* It is necessary to write to the video encoder, as the PIC
 snoops the I2C traffic and will reset us if it doesn't see what
 it judges as 'appropriate' traffic.  Conexant is the most urgent,
 as on 1.0 Xboxes, the PIC was very strict and reset us earlier
 than later models
 */
    // This is focus...
    xcode_outb(I2C_ADDRESS, WRITE_TO(FOCUS_ADDRESS));
    xcode_outb(I2C_REGISTER, FOCUS_COMMAND);
    xcode_outb(I2C_DATA, 0x00000000);
    xcode_outb(I2C_CONTROL, I2C_START_BYTE);

    xcode_inb(I2C_STATUS);
    xcode_ifngoto(I2C_STATUS_DONE, 0x00000002);
    xcode_goto_label(focus_init_part2);           // Success!
    xcode_bittoggle(I2C_STATUS_BUSY, 0x00000000); // Still running?
    xcode_ifngoto(0x00000000, SMBUS_READ_RETRY);  // No result yet, read again.
    xcode_outb(I2C_STATUS, 0x000000ff);
    xcode_goto_label(connexant_init); // Abandon focus, go to connexant

focus_init_part2: // focus phase 2
    xcode_outb(I2C_STATUS, I2C_STATUS_DONE);
    SMB_xcode_Write(FOCUS_COMMAND + 1, 0x00000020);
    xcode_goto_label(focus_init_part3);

connexant_init: // Connexant init attempt.
    xcode_outb(I2C_STATUS, I2C_STATUS_DONE);
    xcode_outb(I2C_ADDRESS, WRITE_TO(CONEXANT_ADDRESS)); // This is the address for connexant.
    xcode_outb(I2C_REGISTER, CONEXANT_DACS);
    xcode_outb(I2C_DATA, 0x0000003f);
    xcode_outb(I2C_CONTROL, I2C_START_BYTE);
    xcode_inb(I2C_STATUS);
    xcode_ifngoto(I2C_STATUS_DONE, 0x00000002);   // Write failed, forward 2
    xcode_goto_label(connexant_init_part2);       // Success!
    xcode_bittoggle(I2C_STATUS_BUSY, 0x00000000); // Still running?
    xcode_ifngoto(0x00000000, SMBUS_READ_RETRY);  // No result yet, read again.
    xcode_outb(I2C_STATUS, 0x000000ff);           // Abandon connexant.
    xcode_outb(I2C_STATUS, I2C_STATUS_DONE);

    xcode_goto_label(xcalibur_init); // Neither of them answered, so it should be a 1.6

connexant_init_part2: // Connexant phase 2
    xcode_outb(I2C_STATUS, I2C_STATUS_DONE);
    SMB_xcode_Write(CONEXANT_TIMING_RESET, 0x00000046);
    SMB_xcode_Write(CONEXANT_AUTOCONFIG, 0x00000000);
    SMB_xcode_Write(CONEXANT_OUTPUT_ROUTING, 0x00000019);
    SMB_xcode_Write(CONEXANT_INPUT_MODE, 0x0000009c);
    SMB_xcode_Write(CONEXANT_INPUT_OPTIONS, 0x00000008);
    SMB_xcode_Write(CONEXANT_OUTPUT, 0x00000001);

// The video encoder is done

focus_init_part3: // Connexant, focus common phase 3.
    // Read the first character of the SMC version
    xcode_outb(I2C_ADDRESS, WRITE_TO(SMC_ADDRESS)); // Select SMC in write mode
    SMB_xcode_Write(SMC_REG_VERSION, 0x00000000);
    xcode_outb(I2C_ADDRESS, READ_FROM(SMC_ADDRESS)); // Select SMC in read mode
    xcode_outb(I2C_REGISTER, SMC_REG_VERSION);
    xcode_outb(I2C_CONTROL, I2C_START_BYTE);
    xcode_inb(I2C_STATUS);
    xcode_ifngoto(I2C_STATUS_DONE, -1); // retry
    xcode_outb(I2C_STATUS, I2C_STATUS_DONE);

    xcode_inb(I2C_DATA); // Nothing uses the answer

    // Not going to add markers in this section. Pointless since self-contained.
    xcode_poke(EARLY_GPU(PRAMDAC_CORE_PLL), 0x00011c01);
    xcode_poke(EARLY_GPU(PRAMDAC_PLL_SELECT), 0x000a0400);
    xcode_poke(EARLY_GPU(PBUS_RAM_PADS_MEASURE), 0x00000000);
    xcode_poke(EARLY_GPU(PBUS_RAM_PADS_SELECT), 0x00000000);
    xcode_poke(EARLY_GPU(GPU_PBUS + 0x264), 0x00000000); // Unknown
    xcode_poke(EARLY_GPU(PBUS_RAM_DQS), 0x00000010);
    xcode_peek(EARLY_GPU(PEXTDEV_STRAPS));
    xcode_bittoggle(0x06000000, 0x00000000);
    xcode_ifngoto(0x00000000, 0x00000004);
    xcode_poke(EARLY_GPU(PBUS_RAM_PADS_FIRST), 0x48480848);
    xcode_poke(EARLY_GPU(PBUS_RAM_PADS(0)), 0x88888888);
    xcode_goto(0x00000007);
    xcode_ifngoto(0x06000000, 0x00000004);
    xcode_poke(EARLY_GPU(PBUS_RAM_PADS_FIRST), 0x09090909);
    xcode_poke(EARLY_GPU(PBUS_RAM_PADS(0)), 0xaaaaaaaa);
    xcode_goto(0x00000003);
    xcode_poke(EARLY_GPU(PBUS_RAM_PADS_FIRST), 0x09090909);
    xcode_poke(EARLY_GPU(PBUS_RAM_PADS(0)), 0xaaaaaaaa);
    xcode_poke(EARLY_GPU(PBUS_RAM_PADS(1)), 0xffffffff);
    xcode_poke(EARLY_GPU(PBUS_RAM_PADS(2)), 0xaaaaaaaa);
    xcode_poke(EARLY_GPU(PBUS_RAM_PADS(3)), 0xaaaaaaaa);
    xcode_poke(EARLY_GPU(PBUS_RAM_PADS(4)), 0x8b8b8b8b);
    xcode_poke(EARLY_GPU(PBUS_RAM_PADS(5)), 0xffffffff);
    xcode_poke(EARLY_GPU(PBUS_RAM_PADS(6)), 0x8b8b8b8b);
    xcode_poke(EARLY_GPU(PBUS_RAM_PADS(7)), 0x8b8b8b8b);
    xcode_poke(EARLY_GPU(PFB_PRECHARGE), 0x00000001);
    xcode_poke(EARLY_GPU(PFB_RAM_EXTENDED_MODE(0)), 0x00100042);
    xcode_poke(EARLY_GPU(PFB_RAM_EXTENDED_MODE(1)), 0x00100042);
    xcode_poke(EARLY_GPU(PFB_RAM_MODE(0)), 0x00000011);
    xcode_poke(EARLY_GPU(PFB_RAM_MODE(1)), 0x00000011);
    xcode_poke(EARLY_GPU(PFB_RAM_MODE(0)), 0x00000032);
    xcode_poke(EARLY_GPU(PFB_RAM_MODE(1)), 0x00000032);
    xcode_poke(EARLY_GPU(PFB_RAM_MODE(0)), 0x00000232);
    xcode_poke(EARLY_GPU(PFB_RAM_MODE(1)), 0x00000232);
    xcode_poke(EARLY_GPU(PFB_REFRESH), 0x00000001);
    xcode_poke(EARLY_GPU(PFB_REFRESH), 0x00000001);
    xcode_poke(EARLY_GPU(PFB_REFRESH_CONTROL), 0x80000000);
    xcode_poke(EARLY_GPU(PBUS_RAM_PADS(8)), 0xaa8baa8b);
    xcode_poke(EARLY_GPU(PBUS_RAM_PADS(9)), 0x0000aa8b);
    xcode_poke(EARLY_GPU(PFB_RAM_TIMING), 0x081205ff);
    xcode_poke(EARLY_GPU(GPU_PBUS + 0x218), 0x00010000); // Unknown, the Xbox kernel reads bit 8
    // Of the ISA bridge and the memory controller. What these registers do is unknown, retail consoles set them too.
    xcode_pciin_a(PCI_ADDRESS(BUS_0, DEV_ISA_BRIDGE, 0, 0x60));
    xcode_bittoggle(0xffffffff, 0x00000400);
    xcode_pciout_a(PCI_ADDRESS(BUS_0, DEV_ISA_BRIDGE, 0, 0x60));
    xcode_pciout(PCI_ADDRESS(BUS_0, DEV_ISA_BRIDGE, 0, 0x4c), 0x0000fdde);
    xcode_pciout(PCI_ADDRESS(BUS_0, DEV_ISA_BRIDGE, 0, 0x9c), 0x871cc707);
    xcode_pciin_a(PCI_ADDRESS(BUS_0, DEV_ISA_BRIDGE, 0, 0xb4));
    xcode_bittoggle(0xfffff0ff, 0x00000f00);
    xcode_pciout_a(PCI_ADDRESS(BUS_0, DEV_ISA_BRIDGE, 0, 0xb4));
    xcode_pciout(PCI_ADDRESS(BUS_0, DEV_HOST_BRIDGE, FUNCTION_DRAM, 0x40), 0xf0f0c0c0);
    xcode_pciout(PCI_ADDRESS(BUS_0, DEV_HOST_BRIDGE, FUNCTION_DRAM, 0x44), 0x00c00000);
    xcode_pciout(PCI_ADDRESS(BUS_0, DEV_HOST_BRIDGE, FUNCTION_DRAM, 0x5c), 0x04070000);
    xcode_goto_label(endExec);

// The 1.6 has settings of the RAM in its EEPROM, at 0xC0 to 0xC3. The X-codes only have one variable, so registers that
// nothing uses yet hold the other ones: the interrupt of DEV_USB_1 the address in the EEPROM, the one of DEV_USB_0 the
// status of the SMBus, and PBUS_RAM_PADS(7) the byte.
xcalibur_init:
    xcode_outb(SMBUS_UNKNOWN_PORT, 0x00000070);
    xcode_poke(EARLY_GPU(PBUS_RAM_INTERFACE(0)), 0x01000010);
    xcode_poke(EARLY_GPU(PBUS_RAM_INTERFACE(7)), 0x66660000);
    xcode_goto_label(xcalibur_init_part2);

label13:
    xcode_poke(EARLY_GPU(PBUS_RAM_INTERFACE(9)), 0x0000000f);
    xcode_poke(EARLY_GPU(PBUS_RAM_INTERFACE(1)), 0x00000000);
    xcode_poke(EARLY_GPU(PBUS_RAM_INTERFACE(3)), 0x00005860);
    xcode_poke(EARLY_GPU(PBUS_RAM_INTERFACE(5)), 0xaaaa0000);
    xcode_poke(EARLY_GPU(PBUS_RAM_INTERFACE(6)), 0x00007d67);
    xcode_poke(EARLY_GPU(PBUS_RAM_INTERFACE(10)), 0x00000000);
    xcode_poke(EARLY_GPU(PBUS_RAM_INTERFACE(11)), 0x00000000);
    xcode_poke(EARLY_GPU(PBUS_RAM_INTERFACE(14)), 0x04000000);
    xcode_poke(EARLY_GPU(PFB_CONFIG_0), 0x03070103);
    xcode_poke(EARLY_GPU(PFB_WBC), 0x11000016);
    xcode_poke(EARLY_GPU(PFB_RAM_CONTROLLER(2)), 0x84848888);
    xcode_poke(EARLY_GPU(PFB_RAM_CONTROLLER(1)), 0xffffcfff);
    xcode_poke(EARLY_GPU(PFB_RAM_CONTROLLER(0)), 0x00000001);
    xcode_poke(EARLY_GPU(PFB_RAM_CONTROLLER(4)), 0x000000df);
    xcode_outb(I2C_ADDRESS, WRITE_TO(SMC_ADDRESS));
    SMB_xcode_Write(SMC_REG_VERSION, 0x00000000);
    xcode_outb(I2C_ADDRESS, READ_FROM(SMC_ADDRESS));
    xcode_outb(I2C_REGISTER, SMC_REG_VERSION);
    xcode_outb(I2C_CONTROL, I2C_START_BYTE);
    xcode_inb(I2C_STATUS);
    xcode_ifngoto(I2C_STATUS_DONE, -1);
    xcode_outb(I2C_STATUS, I2C_STATUS_DONE);
    xcode_inb(I2C_DATA);
    xcode_ifngoto(0x00000050, 0x00000002);
    xcode_goto(0x00000002);
    xcode_pciout(PCI_ADDRESS(BUS_0, DEV_HOST_BRIDGE, FUNCTION_DRAM, DRAM_PLL), 0x01000000);
    xcode_poke(EARLY_GPU(PRAMDAC_CORE_PLL), 0x00011c01);
    xcode_poke(EARLY_GPU(PRAMDAC_PLL_SELECT), 0x000a0400);
    xcode_poke(EARLY_GPU(PBUS_RAM_PADS_MEASURE), 0x00000000);
    xcode_poke(EARLY_GPU(PBUS_RAM_PADS_SELECT), 0x00000000);
    xcode_poke(EARLY_GPU(GPU_PBUS + 0x264), 0x00000000); // Unknown
    xcode_poke(EARLY_GPU(PBUS_RAM_DQS), 0x00000000);
    xcode_goto_label(xcalibur_init_part3);

xcalibur_init_part2:
    xcode_pciout(PCI_ADDRESS(BUS_0, DEV_USB_1, 0, PCI_INTERRUPT), 0x000000c3);

xcalibur_init_part3:
    xcode_outb(I2C_ADDRESS, READ_FROM(EEPROM_ADDRESS));
    xcode_pciin_a(PCI_ADDRESS(BUS_0, DEV_USB_1, 0, PCI_INTERRUPT));
    xcode_outb_a(I2C_REGISTER);
    xcode_outb(I2C_STATUS, 0x00000000);
    xcode_outb(I2C_CONTROL, I2C_START_BYTE);
    xcode_inb(I2C_STATUS);
    xcode_pciout_a(PCI_ADDRESS(BUS_0, DEV_USB_0, 0, PCI_INTERRUPT));
    xcode_bittoggle(I2C_STATUS_BUSY, 0x00000000);
    xcode_ifngoto(I2C_STATUS_BUSY, 0x00000002);
    xcode_goto(SMBUS_READ_RETRY);
    xcode_pciin_a(PCI_ADDRESS(BUS_0, DEV_USB_0, 0, PCI_INTERRUPT));
    xcode_bittoggle(0x000000ff, 0x00000000);
    xcode_ifngoto_label(I2C_STATUS_DONE, xcalibur_init_part3);
    xcode_inb(I2C_DATA);
    xcode_bittoggle(0x000000ff, 0x00000000);
    xcode_poke_a(EARLY_GPU(PBUS_RAM_PADS(7)));
    xcode_pciin_a(PCI_ADDRESS(BUS_0, DEV_USB_1, 0, PCI_INTERRUPT));
    xcode_bittoggle(0x000000ff, 0x00000000);
    xcode_ifngoto_label(0x000000c3, label11);
    xcode_peek(EARLY_GPU(PBUS_RAM_PADS(7)));
    xcode_ifngoto(0x00000042, 0x00000004);
    xcode_peek(EARLY_GPU(PEXTDEV_STRAPS));
    xcode_bittoggle(0xe1f3ffff, 0x800c0000);
    xcode_goto_label(label12);
    xcode_ifngoto(0x00000040, 0x00000004);
    xcode_peek(EARLY_GPU(PEXTDEV_STRAPS));
    xcode_bittoggle(0xe1f3ffff, 0x80080000);
    xcode_goto_label(label12);
    xcode_ifngoto(0x00000002, 0x00000004);
    xcode_peek(EARLY_GPU(PEXTDEV_STRAPS));
    xcode_bittoggle(0xe1f3ffff, 0x80040000);
    xcode_goto_label(label12);
    xcode_peek(EARLY_GPU(PEXTDEV_STRAPS));
    xcode_bittoggle(0xe1f3ffff, 0x80000000);

label12:
    xcode_poke_a(EARLY_GPU(PEXTDEV_STRAPS));
    xcode_pciout(PCI_ADDRESS(BUS_0, DEV_USB_1, 0, PCI_INTERRUPT), 0x000000c2);
    xcode_goto_label(xcalibur_init_part3);

label11:
    xcode_peek(EARLY_GPU(PBUS_RAM_PADS(7)));
    xcode_bittoggle(0x00000001, 0x00000000);
    xcode_ifngoto_label(0x00000000, label14);
    xcode_peek(EARLY_GPU(PBUS_RAM_PADS(7)));

label14_2:
    xcode_bittoggle(0x00000002, 0x00000000);
    xcode_ifngoto_label(0x00000000, label15)
    xcode_peek(EARLY_GPU(PBUS_RAM_PADS(7)));

label15_2:
    xcode_bittoggle(0x00000004, 0x00000000);
    xcode_ifngoto_label(0x00000000, label16)
    xcode_peek(EARLY_GPU(PBUS_RAM_PADS(7)));

label16_2:
    xcode_bittoggle(0x00000008, 0x00000000);
    xcode_ifngoto_label(0x00000000, label17)
    xcode_peek(EARLY_GPU(PBUS_RAM_PADS(7)));

label17_2:
    xcode_bittoggle(0x00000010, 0x00000000);
    xcode_ifngoto_label(0x00000000, label18)
    xcode_peek(EARLY_GPU(PBUS_RAM_PADS(7)));

label18_2:
    xcode_bittoggle(0x00000020, 0x00000000);
    xcode_ifngoto_label(0x00000000, label19)
    xcode_peek(EARLY_GPU(PBUS_RAM_PADS(7)));

label19_2:
    xcode_bittoggle(0x00000040, 0x00000000);
    xcode_ifngoto_label(0x00000000, label20)
    xcode_peek(EARLY_GPU(PBUS_RAM_PADS(7)));

label20_2:
    xcode_bittoggle(0x00000080, 0x00000000);
    xcode_ifngoto_label(0x00000000, label21)

label21_2:

    xcode_pciin_a(PCI_ADDRESS(BUS_0, DEV_USB_1, 0, PCI_INTERRUPT));
    xcode_bittoggle(0x000000ff, 0x00000000);

    xcode_ifngoto_label(0x000000c2, label22)

    xcode_peek(EARLY_GPU(PBUS_RAM_PADS(7)));
    xcode_bittoggle(0xffff0000, 0x00000000);
    xcode_poke_a(EARLY_GPU(PBUS_RAM_INTERFACE(2)));
    xcode_pciout(PCI_ADDRESS(BUS_0, DEV_USB_1, 0, PCI_INTERRUPT), 0x000000c1);

    xcode_goto_label(label13)

label22:

    xcode_pciin_a(PCI_ADDRESS(BUS_0, DEV_USB_1, 0, PCI_INTERRUPT));
    xcode_bittoggle(0x000000ff, 0x00000000);
    xcode_ifngoto_label(0x000000c1, label23)
    xcode_peek(EARLY_GPU(PBUS_RAM_PADS(7)));
    xcode_poke_a(EARLY_GPU(PBUS_RAM_PADS(0)));
    xcode_pciout(PCI_ADDRESS(BUS_0, DEV_USB_1, 0, PCI_INTERRUPT), 0x000000c0);
    xcode_goto_label(xcalibur_init_part3)

label23:

    xcode_peek(EARLY_GPU(PBUS_RAM_PADS(7)));
    xcode_poke_a(EARLY_GPU(PBUS_RAM_PADS_FIRST));

    xcode_pciout(PCI_ADDRESS(BUS_0, DEV_USB_1, 0, PCI_INTERRUPT), 0x000000c3);
    xcode_goto_label(extendedEndExec)

label14:
    xcode_peek(EARLY_GPU(PBUS_RAM_PADS(7)));
    xcode_bittoggle(0xffffffff, 0x01010100);
    xcode_poke_a(EARLY_GPU(PBUS_RAM_PADS(7)));
    xcode_goto_label(label14_2);

label15:
    xcode_peek(EARLY_GPU(PBUS_RAM_PADS(7)));
    xcode_bittoggle(0xffffffff, 0x02020200);
    xcode_poke_a(EARLY_GPU(PBUS_RAM_PADS(7)));
    xcode_goto_label(label15_2);

label16:
    xcode_peek(EARLY_GPU(PBUS_RAM_PADS(7)));
    xcode_bittoggle(0xffffffff, 0x04040400);
    xcode_poke_a(EARLY_GPU(PBUS_RAM_PADS(7)));
    xcode_goto_label(label16_2);

label17:
    xcode_peek(EARLY_GPU(PBUS_RAM_PADS(7)));
    xcode_bittoggle(0xffffffff, 0x08080800);
    xcode_poke_a(EARLY_GPU(PBUS_RAM_PADS(7)));
    xcode_goto_label(label17_2);

label18:
    xcode_peek(EARLY_GPU(PBUS_RAM_PADS(7)));
    xcode_bittoggle(0xffffffff, 0x10101000);
    xcode_poke_a(EARLY_GPU(PBUS_RAM_PADS(7)));
    xcode_goto_label(label18_2);

label19:
    xcode_peek(EARLY_GPU(PBUS_RAM_PADS(7)));
    xcode_bittoggle(0xffffffff, 0x20202000);
    xcode_poke_a(EARLY_GPU(PBUS_RAM_PADS(7)));
    xcode_goto_label(label19_2);

label20:
    xcode_peek(EARLY_GPU(PBUS_RAM_PADS(7)));
    xcode_bittoggle(0xffffffff, 0x40404000);
    xcode_poke_a(EARLY_GPU(PBUS_RAM_PADS(7)));
    xcode_goto_label(label20_2);

label21:
    xcode_peek(EARLY_GPU(PBUS_RAM_PADS(7)));
    xcode_bittoggle(0xffffffff, 0x80808000);
    xcode_poke_a(EARLY_GPU(PBUS_RAM_PADS(7)));
    xcode_goto_label(label21_2);

extendedEndExec:

    xcode_poke(EARLY_GPU(PBUS_RAM_PADS(7)), 0x00000000);
    xcode_poke(EARLY_GPU(PBUS_RAM_PADS(1)), 0xffffffff);
    xcode_poke(EARLY_GPU(PBUS_RAM_PADS(2)), 0xaaaaaaaa);
    xcode_poke(EARLY_GPU(PBUS_RAM_PADS(3)), 0xaaaaaaaa);
    xcode_poke(EARLY_GPU(PBUS_RAM_PADS(4)), 0x8b8b8b8b);
    xcode_poke(EARLY_GPU(PBUS_RAM_PADS(5)), 0xffffffff);
    xcode_poke(EARLY_GPU(PBUS_RAM_PADS(6)), 0x8b8b8b8b);
    xcode_poke(EARLY_GPU(PBUS_RAM_PADS(7)), 0x8b8b8b8b);
    xcode_poke(EARLY_GPU(PFB_PRECHARGE), 0x00000001);
    xcode_poke(EARLY_GPU(PFB_RAM_EXTENDED_MODE(0)), 0x00100000);
    xcode_poke(EARLY_GPU(PFB_RAM_EXTENDED_MODE(1)), 0x00100000);
    xcode_poke(EARLY_GPU(PFB_RAM_MODE(0)), 0x00000011);
    xcode_poke(EARLY_GPU(PFB_RAM_MODE(1)), 0x00000011);
    xcode_poke(EARLY_GPU(PFB_RAM_MODE(0)), 0x00000032);
    xcode_poke(EARLY_GPU(PFB_RAM_MODE(1)), 0x00000032);
    xcode_poke(EARLY_GPU(PFB_RAM_MODE(0)), 0x00000232);
    xcode_poke(EARLY_GPU(PFB_RAM_MODE(1)), 0x00000232);
    xcode_poke(EARLY_GPU(PFB_REFRESH), 0x00000001);
    xcode_poke(EARLY_GPU(PFB_REFRESH), 0x00000001);
    xcode_poke(EARLY_GPU(PFB_REFRESH_CONTROL), 0x80000000);
    xcode_poke(EARLY_GPU(PBUS_RAM_PADS(8)), 0xaa8baa8b);
    xcode_poke(EARLY_GPU(PBUS_RAM_PADS(9)), 0x00005474);
    xcode_poke(EARLY_GPU(PFB_RAM_TIMING), 0x081205ff);
    xcode_poke(EARLY_GPU(GPU_PBUS + 0x218), 0x00000000); // Unknown, the Xbox kernel reads bit 8

    // Of the ISA bridge and the memory controller. What these registers do is unknown, retail consoles set them too.
    xcode_pciin_a(PCI_ADDRESS(BUS_0, DEV_ISA_BRIDGE, 0, 0x60));
    xcode_bittoggle(0xffffffff, 0x00000400);
    xcode_pciout_a(PCI_ADDRESS(BUS_0, DEV_ISA_BRIDGE, 0, 0x60));

    xcode_pciout(PCI_ADDRESS(BUS_0, DEV_ISA_BRIDGE, 0, 0x4c), 0x0000fdde);
    xcode_pciout(PCI_ADDRESS(BUS_0, DEV_ISA_BRIDGE, 0, 0x9c), 0x871cc707);
    xcode_pciin_a(PCI_ADDRESS(BUS_0, DEV_ISA_BRIDGE, 0, 0xb4));
    xcode_bittoggle(0xfffff0ff, 0x00000f00);
    xcode_pciout_a(PCI_ADDRESS(BUS_0, DEV_ISA_BRIDGE, 0, 0xb4));
    xcode_pciout(PCI_ADDRESS(BUS_0, DEV_HOST_BRIDGE, FUNCTION_DRAM, 0x40), 0xf0f0c0c0);
    xcode_pciout(PCI_ADDRESS(BUS_0, DEV_HOST_BRIDGE, FUNCTION_DRAM, 0x44), 0x00000000);
    xcode_pciout(PCI_ADDRESS(BUS_0, DEV_HOST_BRIDGE, FUNCTION_DRAM, 0x5c), 0x00000000);

endExec:                                  // There is no going back now.
    xcode_pciout(PCI_ADDRESS(BUS_0, DEV_HOST_BRIDGE, FUNCTION_DRAM, DRAM_PLL), 0x00230801); // MPLL coefficient (for FSB) (MEM_PDIV = 2, FSB_PMULT = 3, NMULT = 8, MDIV = 1). Default 0x00230801
    xcode_pciout(PCI_ADDRESS(BUS_0, DEV_HOST_BRIDGE, FUNCTION_DRAM, DRAM_PLL), 0x01230801); // "override" version of above
    xcode_goto(1);                                                                          // NOP
    xcode_goto(1);                                                                          // NOP

    // Set up RAM configuration
    xcode_poke(EARLY_GPU(PFB_CONFIG_1), 0x11449010); // Assume 256MB (9 column bits + AP on 'A9')
    xcode_poke(0x00001048, 0xCAFEBABE);              // Write to a word that has the A8 column bit set. A standard Xbox won't care about A8 being set
    xcode_peek(EARLY_GPU(PBUS_RAM_DQS));             // Add early DQS
    xcode_bittoggle(0xFFFFFFFF, PBUS_RAM_DQS_EARLY); // Add early DQS
    xcode_poke_a(EARLY_GPU(PBUS_RAM_DQS));           // Add early DQS - required to ensure accurate reading on 256Mbit RAM
    xcode_peek(0x00000048)                           // Read back to see if it was actually written to the same address with A8 = 0
    xcode_ifngoto_label(0xCAFEBABE, ram_256mbit_detected);
    xcode_poke(EARLY_GPU(PFB_CONFIG_1), 0x11448000); // Use normal xbox config
    xcode_peek(EARLY_GPU(PBUS_RAM_DQS));             // Remove early DQS
    xcode_bittoggle(~PBUS_RAM_DQS_EARLY, 0x0);       // Remove early DQS
    xcode_poke_a(EARLY_GPU(PBUS_RAM_DQS));           // Remove early DQS - required to stabilise stock RAM
    xcode_goto_label(ram_setup_exit);
ram_256mbit_detected:
    xcode_pciout(PCI_ADDRESS(BUS_0, DEV_HOST_BRIDGE, 0, HOST_BRIDGE_RAM_LIMIT), 0x0FFFFFFF); // Set 256MB of RAM
    xcode_poke(EARLY_GPU(PFB_CONFIG_0), 0x03070103);                                         // Enable the second rank to check for its presence
    xcode_poke(0x08001234, 0xDEADBEEF);                                                      // 128MB/256MB check
    xcode_peek(0x08001234);
    xcode_ifngoto_label(0xDEADBEEF, only_128MB_ram);
    xcode_goto_label(ram_setup_exit);
only_128MB_ram:
    xcode_pciout(PCI_ADDRESS(BUS_0, DEV_HOST_BRIDGE, 0, HOST_BRIDGE_RAM_LIMIT), 0x07FFFFFF); // Set 128MB of RAM
    xcode_poke(EARLY_GPU(PFB_CONFIG_0), 0x03070003);                                         // required for booting MS BIOSes
ram_setup_exit:

    // Set USB interrupts to IRQ 0
    xcode_pciout(PCI_ADDRESS(BUS_0, DEV_USB_0, 0, PCI_INTERRUPT), 0x00000000);
    xcode_pciout(PCI_ADDRESS(BUS_0, DEV_USB_1, 0, PCI_INTERRUPT), 0x00000000);

    /* ----  Report Memory Size to PIC scratch register ---- */
    // We emulate Good memory result to PIC
    xcode_outb(I2C_STATUS, I2C_STATUS_DONE);
    xcode_outb(I2C_ADDRESS, WRITE_TO(SMC_ADDRESS));
    SMB_xcode_Write(SMC_REG_RAM_RESULT_1, 0x0F);
    SMB_xcode_Write(SMC_REG_RAM_RESULT_2, 0xF0);

    /* ---- Reload Nvidia Registers  ------------------------*/

    xcode_pciout(PCI_ADDRESS(BUS_0, DEV_AGP_BRIDGE, 0, PCI_BRIDGE_MEMORY), 0xfdf0fd00);
    xcode_pciout(PCI_ADDRESS(BUS_1, DEV_GPU, 0, PCI_BASE_ADDRESS), GPU_BASE);

// Visor trick (EIP overflow)
#define ASM_START 0xFF0
    xcode_poke(0x00000000, 0xB8 + (ASM_START << 8)); // Write a jump to flash into RAM address 0
    xcode_poke(0x00000004, 0x00E0FFFF);
    xcode_END(0x00000806);

    // This is the Main Entry point
    .org ASM_START

    // The jump that the X-codes wrote to address 0 leads here. This still runs from flash.

    // Turn off the interrupt controller of the CPU (APIC)
    movl    $MSR_APIC_BASE, %ecx
    xor     %eax, %eax
    xor     %edx, %edx
    wrmsr

    // Turn off the cache, with bits 30 (CD, cache disable) and 29 (NW, not write through)
    mov     %cr0, %eax
    orl     $0x60000000, %eax
    mov     %eax, %cr0
    wbinvd

    // Flush the TLB. The value doesn't matter, paging is off.
    mov     %eax, %eax
    mov     %eax, %cr3

    // Clear Memory Type register
    movl    $MSR_MTRR_DEF_TYPE, %ecx
    xor     %eax, %eax
    xor     %edx, %edx
    wrmsr

    // MTRR for RAM
    // from address 0, Writeback Caching, 256MB range
    movl    $MSR_MTRR_PHYSBASE(0), %ecx
    movl    $0x00000000, %edx
    movl    $0x00000006, %eax // == WB_CACHE == 6
    wrmsr
    // MASK0 set to 0xf0000[000] == 256M
    movl    $MSR_MTRR_PHYSMASK(0), %ecx
    movl    $0x0000000f, %edx
    movl    $0xf0000800, %eax
    wrmsr

    // MTRR for shadow RAM
    // from address 0xf0000000, Write-combining Caching, 128MB range
    // Even with 256MB RAM present, shadow RAM cannot be bigger than 128MB
    movl    $MSR_MTRR_PHYSBASE(1), %ecx
    movl    $0x00000000, %edx
    movl    $0xf0000001, %eax // Write-Combining == 1
    wrmsr
    // MASK1 set to 0xf8000[000] == 128M
    movl    $MSR_MTRR_PHYSMASK(1), %ecx
    movl    $0x0000000f, %edx
    movl    $0xf8000800, %eax
    wrmsr

    // MTRR for flash ROM
    // from address 0xFF000000, uncacheable, 16MB range
    // Caching flash stops xblast from booting properly, and would break flash chip identification and programming
    movl    $MSR_MTRR_PHYSBASE(2), %ecx
    movl    $0x00000000, %edx
    movl    $0xFF000000, %eax
    wrmsr
    // MASK2 set to 0xFF000[000] = 16MB
    movl    $MSR_MTRR_PHYSMASK(2), %ecx
    movl    $0x0000000F, %edx
    movl    $0xFF000800, %eax
    wrmsr

    // Clear the rest of the MTRRs
    xor     %eax, %eax
    xor     %edx, %edx
    mov     $10, %bl
mtrr_loop:
    inc     %ecx // IA32_MTRR_PHYS Base and MASK 3 to 7
    wrmsr
    dec     %bl
    jnz     mtrr_loop

    // Default MTRR set to uncacheable
    movl    $MSR_MTRR_DEF_TYPE, %ecx
    xor     %edx, %edx
    movl    $0x800, %eax
    wrmsr

    // Turn on the cache
    movl    %cr0, %eax
    mov     %eax, %ebx
    andl    $0x9FFFFFFF, %eax
    movl    %eax, %cr0

    cld

#define SMCReadByte(addr) \
    movl %edx, %ebp; /* Save edx */ \
    2:; \
    movb addr, %al; \
    movw $I2C_REGISTER, %dx; \
    outb %al, %dx; \
    movb $I2C_START_BYTE, %al; /*control register */ \
    movw $I2C_CONTROL, %dx; \
    outb %al, %dx; \
    movw $I2C_STATUS, %dx; \
    1:; \
    inb %dx, %al; /*Read status register */ \
    and $I2C_STATUS_ENDED, %al; \
    jz 1b; /*Wait for transaction done */ \
    and $I2C_STATUS_DONE, %al; \
    jz 2b; /* Retry */ \
    movb $0xFF, %al; /*Clear flags */ \
    movw $I2C_STATUS, %dx; \
    outb %al, %dx; \
    movw $I2C_DATA, %dx; \
    inb %dx, %al; /*Read status register */ \
    movl %ebp, %edx; /* Restore edx */

#define SMCWriteByte(addr, val); \
    movl %edx, %ebp; /* Save edx */ \
    2:; \
    movb addr, %al; \
    movw $I2C_REGISTER, %dx; \
    outb %al, %dx; \
    movb val, %al; \
    movw $I2C_DATA, %dx; \
    outb %al, %dx; \
    movb $I2C_START_BYTE, %al; /*control register */ \
    movw $I2C_CONTROL, %dx; \
    outb %al, %dx; \
    movw $I2C_STATUS, %dx; \
    1:; \
    inb %dx, %al; /*Read status register */ \
    and $I2C_STATUS_ENDED, %al; \
    jz 1b; /*Wait for transaction done */ \
    and $I2C_STATUS_DONE, %al; \
    jz 2b; /* Retry */ \
    movb $0xFF, %al; /*Clear flags */ \
    movw $I2C_STATUS, %dx; \
    outb %al, %dx; \
    movl %ebp, %edx; /* Restore edx */

    // SMC challenge (formerly BootPerformPicChallengeResponseAction)
    // The challenge is done here rather than after loading RAM because it is quicker to stop the
    // SMC from giving us any resets. Since the 1.0 SMC is particularly strict, it would time out
    // in some conditions (such as when software bank switching on an Xecuter X3)
    movb    $READ_FROM(SMC_ADDRESS), %al // Select SMC in read mode
    movw    $I2C_ADDRESS, %dx
    outb    %al, %dx

    SMCReadByte($(SMC_REG_CHALLENGE + 1))
    mov     %al, %bl
    SMCReadByte($(SMC_REG_CHALLENGE + 2))
    mov     %al, %cl
    SMCReadByte($(SMC_REG_CHALLENGE + 3))
    mov     %al, %dl
    SMCReadByte($SMC_REG_CHALLENGE)

    // b3 in ch
    mov     %al, %ch
    shl     $2, %ch
    mov     %bl, %ah
    add     $0x39, %ah
    xor     %ah, %ch
    mov     %cl, %ah
    shr     $2, %ah
    xor     %ah, %ch
    mov     %dl, %ah
    add     $0x63, %ah
    xor     %ah, %ch
    // b4 in dh
    mov     %al, %dh
    add     $0x0B, %dh
    mov     %bl, %ah
    shr     $2, %ah
    xor     %ah, %dh
    mov     %cl, %ah
    add     $0x1B, %ah
    xor     %ah, %dh

    mov     $0x33, %ah // b1
    mov     $0xED, %bh // b2

    mov     $4, %bl
challenge_loop:
    mov     %bh, %al
    xor     %ch, %al
    add     %al, %ah
    mov     %ah, %al
    xor     %dh, %al
    add     %al, %bh

    dec     %bl
    jne     challenge_loop

    // Send challenge response
    movb    $WRITE_TO(SMC_ADDRESS), %al // Select SMC in write mode
    movw    $I2C_ADDRESS, %dx
    outb    %al, %dx
    SMCWriteByte($SMC_REG_CHALLENGE_ANSWER, %ah)
    SMCWriteByte($(SMC_REG_CHALLENGE_ANSWER + 1), %bh)
    SMCWriteByte($SMC_REG_VERSION, $0x00)

#if BUILD_RAMTEST
    // Boot to xblast or ram test? check DVD drive
    movb    $READ_FROM(SMC_ADDRESS), %al // Select SMC in read mode
    movw    $I2C_ADDRESS, %dx
    outb    %al, %dx
    SMCReadByte($SMC_REG_TRAY_STATE)
    cmp     $0x01, %al
    jne     flash_code // Go to ram test
#endif

    // copy everything into RAM

    mov     $_ram_location, %edi
    mov     $_start_ramcopy, %esi
    mov     $(_size_ramcopy + 6), %ecx
    shr     $2, %ecx // 4 bytes at a time
    rep movsl

    jmp     initaftermemcpy

// x86 asm equivalents of some useful xcodes
// edi is the accumulator
#define x86code_poke(val1,val2) movl $val1, %eax; \
    movl $val2, (%eax)

#define x86code_pciout(val1,val2) movw $PCI_ADDRESS_PORT, %dx; \
    movl $val1, %eax; \
    outl %eax, %dx; \
    add $4, %dx; \
    movl $val2, %eax; \
    outl %eax, %dx

#define x86code_outb(val1,val2) movb $val2, %al; \
    movw $val1, %dx; \
    outb %al, %dx

// Using ebp as the return address for function 'calls'. For when we can't trust RAM to hold a stack
#define CALL_CUSTOM(addr) movl $3f, %ebp; \
    jmp addr; \
    3:

// Seeded pseudo-random number generator, in ecx
#define LFSR_SEED     0x149E22C1
#define TEST_MIN_ADDR 0x00000000
#define TEST_MAX_ADDR 0x00400000 // Testing the whole of RAM would take an extremely long time. This still exercises all address pins
#define LFSR_STEP() shr $1, %ecx; \
    jc 1f; \
    xor $0x80200003, %ecx; \
    1:;

// The pattern has 4 steps, red in the upper half and green in the lower half
.macro SHOW_LED pattern
    mov     $((SMC_REG_LED_SEQUENCE << 8) + \pattern), %ax
    CALL_CUSTOM(smbus_send)
    mov     $((SMC_REG_LED_MODE << 8) + SMC_MODE_CUSTOM), %ax
    CALL_CUSTOM(smbus_send)
.endm

// Shows ebx to whoever listens to the bus. The SMC isn't known to have these registers.
#define DEBUG_LOWEST_BYTE 0x8F
#define DEBUG_OTHER_BYTES 0x8E

.macro SEND_EBX
    mov     $DEBUG_LOWEST_BYTE, %ah
    mov     %bl, %al
    CALL_CUSTOM(smbus_send)
    mov     $DEBUG_OTHER_BYTES, %ah
    mov     %bh, %al
    CALL_CUSTOM(smbus_send)
    shr     $16, %ebx
    mov     $DEBUG_OTHER_BYTES, %ah
    mov     %bl, %al
    CALL_CUSTOM(smbus_send)
    mov     $DEBUG_OTHER_BYTES, %ah
    mov     %bh, %al
    CALL_CUSTOM(smbus_send)
.endm

// ebx is the address under test, ecx is the value
.macro START_BANK offset, seed
    mov     $TEST_MIN_ADDR, %ebx
    .if \offset
    add     $\offset, %ebx
    .endif
    mov     $LFSR_SEED+\seed, %ecx
.endm

// Fills a bank with random numbers, then reads them back. Each group of 0x40 bytes has 0x10 of every bank.
.macro TEST_BANK offset, seed
    START_BANK \offset, \seed
2:
    mov     %ecx, (%ebx)
    LFSR_STEP()
    mov     %ecx, 4(%ebx)
    LFSR_STEP()
    mov     %ecx, 8(%ebx)
    LFSR_STEP()
    mov     %ecx, 12(%ebx)
    LFSR_STEP()

    add     $0x40, %ebx
    cmp     $TEST_MAX_ADDR, %ebx
    jl      2b

    wbinvd // Or it would be read from the cache
    START_BANK \offset, \seed
2:
    cmp     %ecx, (%ebx)
    jne     bad_result
    LFSR_STEP()
    cmp     %ecx, 4(%ebx)
    jne     bad_result_word1
    LFSR_STEP()
    cmp     %ecx, 8(%ebx)
    jne     bad_result_word2
    LFSR_STEP()
    cmp     %ecx, 12(%ebx)
    jne     bad_result_word3
    LFSR_STEP()

    add     $0x40, %ebx
    cmp     $TEST_MAX_ADDR, %ebx
    jl      2b
.endm

flash_code:
    // This is the code that tests the lower half of RAM and reports back if it works or not

    x86code_pciout(PCI_ADDRESS(BUS_0, DEV_HOST_BRIDGE, 0, HOST_BRIDGE_RAM_LIMIT), 0x0FFFFFFF) // Allow the full 256MB
    x86code_outb(I2C_ADDRESS, WRITE_TO(SMC_ADDRESS)) // Select SMC in write mode

    SHOW_LED 0x88 // Orange, 25% of the time

    // Disable cache
    mov     %cr0, %eax
    orl     $0x60000000, %eax
    mov     %eax, %cr0
    // Empty cache
    wbinvd
    // Set flash cache to be write-back cacheable
    movl    $MSR_MTRR_PHYSBASE(2), %ecx
    movl    $0x00000000, %edx
    movl    $0xFF000006, %eax
    wrmsr
    // Enable cache
    movl    %cr0, %eax
    mov     %eax, %ebx
    andl    $0x9FFFFFFF, %eax
    movl    %eax, %cr0

    // Use 9 column bits, AP select bit, and timing switch
#if RAMTEST_256MB
    wbinvd
    x86code_poke((GPU_BASE + PFB_CONFIG_1), 0x11449010)
    x86code_poke((GPU_BASE + PBUS_RAM_DQS), 0x00000110)
    wbinvd
#endif

    SHOW_LED 0xCC // Orange, 50% of the time

    TEST_BANK 0x00, 0
    SHOW_LED 0x82 // Red, off, green, off
    TEST_BANK 0x10, 5
    SHOW_LED 0xC3 // Red, red, green, green
    TEST_BANK 0x20, 29
    SHOW_LED 0xAF // Orange, green, orange, green
    TEST_BANK 0x30, 76

    SHOW_LED 0x05 // Done: green, blinks fast
    jmp     infloop

// ebx points at the first word of the group. Move it to the word that failed
bad_result_word3:
    add     $4, %ebx
bad_result_word2:
    add     $4, %ebx
bad_result_word1:
    add     $4, %ebx
bad_result:
    // Report error
    movl    %ebx, %esp // Save ebx, there's no stack here

    // Look at bits 5:4 of %ebx
    and     $0x30, %bl
    shr     $4, %bl
    movzx   %bl, %eax

    // Index ledcodes
    mov     $ledcodes, %ebx
    add     %eax, %ebx
    mov     (%ebx), %al

    // Set LED
    mov     $SMC_REG_LED_SEQUENCE, %ah
    CALL_CUSTOM(smbus_send)
    mov     $((SMC_REG_LED_MODE << 8) + SMC_MODE_CUSTOM), %ax
    CALL_CUSTOM(smbus_send)

    movl    %esp, %ebx

    // Address of the fault
    SEND_EBX

    // Actual data
    movl    %esp, %ebx // The address was shifted out while sending it
    mov     (%ebx), %ebx
    SEND_EBX

    // Expected data
    mov     %ecx, %ebx
    SEND_EBX

infloop:
    jmp     infloop

ledcodes:
    .byte 0x00 // xxxx
    .byte 0x10 // rxxx
    .byte 0x31 // roxx
    .byte 0x53 // rgox

smbus_send: // Sends ah then al over SMBus
    mov     %edx, %esi

    xchg    %al, %ah // Send the upper byte first
    movw    $I2C_REGISTER, %dx
    outb    %al, %dx // SMBus first byte (al)

    xchg    %al, %ah // Send lower byte
    movw    $I2C_DATA, %dx
    outb    %al, %dx // SMBus second byte (al)

    x86code_outb(I2C_CONTROL, I2C_START_BYTE)
1:
    // like xcode_inb(I2C_STATUS)
    movw    $I2C_STATUS, %dx
    inb     %dx, %al
    // like xcode_ifngoto_label(I2C_STATUS_DONE, 1b)
    cmp     $I2C_STATUS_DONE, %al
    jne     1b
    x86code_outb(I2C_STATUS, I2C_STATUS_DONE)

    mov     %esi, %edx
    // return
    jmp     *%ebp

    // Everything below was copied to RAM and runs from there, see bootrom.ld

    .section .text, "ax"

    // Imagebld writes the SHA-1 hash of the loader here, the C code checks it
    .byte 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
    .byte 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
    .long _size_2bl

    .org 0x19
tableGdt:

    .byte 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 // 0x00 dummy
    .byte 0xff, 0xff, 0x00, 0x00, 0x00, 0x9b, 0xcf, 0x00 // 0x08 code32
    .byte 0xff, 0xff, 0x00, 0x00, 0x00, 0x9b, 0xcf, 0x00 // 0x10 code32
    .byte 0xff, 0xff, 0x00, 0x00, 0x00, 0x93, 0xcf, 0x00 // 0x18 data32
    .byte 0xff, 0xff, 0x00, 0x00, 0x00, 0x9b, 0x8f, 0x00 // 0x20 code16 (8f indicates 4K granularity, ie, huge limit)
    .byte 0xff, 0xff, 0x00, 0x00, 0x00, 0x93, 0x8f, 0x00 // 0x28 data16
    .byte 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 // Dummy

tableGdtDescriptor:

    .word 0x30
    .long tableGdt
    .word 0x0 // Padding

tableIdtDescriptor:

    .word 2048
    .long 0x400000
    .word 0x0 // Padding

initaftermemcpy:
    // Clear the IDT and what comes after it, 80KB
    xor     %eax, %eax
    mov     $0x5000, %ecx // 4 bytes at a time
    mov     $0x400000, %edi
    rep stosl

    lidt    tableIdtDescriptor
    lgdt    tableGdtDescriptor

    // Kill the LDT, if any
    xor     %eax, %eax
    lldt    %ax

    // Reload CS as 0010 from the new GDT using a far jump
    .byte 0xEA // jmp far 0010:reload_cs
    .long reload_cs
    .word 0x0010
    .align 16

reload_cs:

    // CS is now a valid entry in the GDT.  Set SS, DS, and ES to valid
    // descriptors, but clear FS and GS as they are not necessary.

    // Set SS, DS, and ES to a data32 segment with maximum limit.
    movw    $0x0018, %ax
    mov     %eax, %ss
    mov     %eax, %ds
    mov     %eax, %es

    // Clear FS and GS
    xor     %eax, %eax
    mov     %eax, %fs
    mov     %eax, %gs

    movl    $0x1ffff0, %esp

    mov     $0x8, %al
    mov     $SYSTEM_CONTROL_PORT, %dx
    out     %al, %dx

    // Enable IDE and NIC
    mov     $PCI_ADDRESS(BUS_0, DEV_ISA_BRIDGE, 0, ISA_BRIDGE_DEVICES), %eax
    movw    $PCI_ADDRESS_PORT, %dx
    outl    %eax, %dx
    movw    $PCI_DATA_PORT, %dx
    movl    $0x40000000, %eax
    outl    %eax, %dx

    // Let the GPU use the page table of the AGP memory
    mov     $PCI_ADDRESS(BUS_0, DEV_HOST_BRIDGE, 0, HOST_BRIDGE_AGP_MEMORY), %eax
    movw    $PCI_ADDRESS_PORT, %dx
    outl    %eax, %dx
    movw    $PCI_DATA_PORT, %dx
    movl    $AGP_MEMORY_TRANSLATION, %eax
    outl    %eax, %dx

    jmp     BootStartBiosLoader // In 2bBootStartBios.c
