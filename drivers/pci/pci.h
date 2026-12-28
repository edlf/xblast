/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#ifndef DRIVERS_PCI_PCI_H_
#define DRIVERS_PCI_PCI_H_

void          BootPciPeripheralInitialization(void);
void          BootAGPBUSInitialization(void);
void          BootDetectMemorySize(void);

void          PciWriteByte(unsigned int bus, unsigned int dev, unsigned int func,
                           unsigned int reg_off, unsigned char byteval);
unsigned char PciReadByte(unsigned int bus, unsigned int dev, unsigned int func, unsigned int reg_off);
unsigned int  PciWriteDword(unsigned int bus, unsigned int dev, unsigned int func, unsigned int reg_off, unsigned int dw);
unsigned int  PciReadDword(unsigned int bus, unsigned int dev, unsigned int func, unsigned int reg_off);

#endif /* DRIVERS_PCI_PCI_H_ */
