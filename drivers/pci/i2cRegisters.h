// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef DRIVERS_PCI_I2CREGISTERS_H_
#define DRIVERS_PCI_I2CREGISTERS_H_

// The I2C (SMBus) controller, also used by the 2BL. Same as the AMD756 one, that has a driver in Linux: i2c-amd756.c
#define I2C_IO_BASE 0xC000

#define I2C_STATUS     (I2C_IO_BASE + 0) // Word. Writing a bit back clears it.
#define I2C_CONTROL    (I2C_IO_BASE + 2)
#define I2C_ADDRESS    (I2C_IO_BASE + 4) // Address of the device << 1, and I2C_ADDRESS_READ
#define I2C_DATA       (I2C_IO_BASE + 6) // Word. The number of bytes for a block.
#define I2C_REGISTER   (I2C_IO_BASE + 8) // Register of the device
#define I2C_BLOCK_DATA (I2C_IO_BASE + 9) // One byte after the other

#define I2C_ADDRESS_READ 0x01

// I2C_STATUS
#define I2C_STATUS_ABORTED   0x0001
#define I2C_STATUS_COLLISION 0x0002
#define I2C_STATUS_ERROR     0x0004 // No answer for example
#define I2C_STATUS_BUSY      0x0008 // Our transfer is still running
#define I2C_STATUS_DONE      0x0010
#define I2C_STATUS_TIMEOUT   0x0020
#define I2C_STATUS_BUS_BUSY  0x0800
#define I2C_STATUS_ENDED     (I2C_STATUS_COLLISION | I2C_STATUS_ERROR | I2C_STATUS_DONE | I2C_STATUS_TIMEOUT)

// I2C_CONTROL
#define I2C_CONTROL_BYTE  0x02
#define I2C_CONTROL_WORD  0x03
#define I2C_CONTROL_BLOCK 0x05
#define I2C_CONTROL_START 0x08
#define I2C_CONTROL_WRITE 0x10 // Not in the Linux driver. This code always had it for writes, and not for reads.

// A transfer takes about 1 ms, and the SMBus standard lets a slow device stretch it by 25 ms
#define I2C_TIMEOUT_MS 50

#endif /* DRIVERS_PCI_I2CREGISTERS_H_ */
