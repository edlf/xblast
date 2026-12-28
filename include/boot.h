#ifndef _Boot_H_
#define _Boot_H_

/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

// What the loader that started us is, and has read. From the header of the image.
extern unsigned int cromwell_config;
extern unsigned int cromwell_retryload;
extern unsigned int cromwell_2blversion;
extern unsigned int cromwell_2blsize;

// Values of cromwell_config
#define XROMWELL 0
#define CROMWELL 1

extern unsigned int xbox_ram; // In MB

void                BootResetAction(void);

#endif // _Boot_H_
