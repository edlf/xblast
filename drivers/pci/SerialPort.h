// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef DRIVERS_PCI_SERIALPORT_H_
#define DRIVERS_PCI_SERIALPORT_H_

#include <stdbool.h>

// The serial port of a Super I/O chip on the LPC bus, for the debug messages: 115200 baud, 8 data bits, no parity, 1 stop bit.
// Normal consoles don't have one, then nothing is sent.

void initSerialPort(void); // Also finds out if there is one
bool hasSerialPort(void);  // If there was one at the start. When it stops responding, nothing more is sent.
void sendTextSerial(const char* text);

#endif /* DRIVERS_PCI_SERIALPORT_H_ */
