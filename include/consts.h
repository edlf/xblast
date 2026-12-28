#ifndef _Consts_H_
#define _Consts_H_

/*
 *
 * includes for startup code in a form usable by the .S files
 *
 */

/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/


#define I2C_IO_BASE 0xC000

#define SERIAL_PORT 0x3F8
#define SERIAL_IRQ  4

#define BUS_0 0
#define BUS_1 1

#define DEV_0  0x00
#define DEV_1  0x01
#define DEV_2  0x02
#define DEV_3  0x03
#define DEV_4  0x04
#define DEV_5  0x05
#define DEV_6  0x06
#define DEV_9  0x09
#define DEV_1e 0x1e

#define FUNC_0 0
/*
#define boot_post_macro(value)                     \
        movb    $(value), %al                           ;\
        outb    %al, $0x80
*/

#endif // _Consts_H_
