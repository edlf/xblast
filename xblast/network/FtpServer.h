// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef NETWORK_FTPSERVER_H_
#define NETWORK_FTPSERVER_H_

#include <stdbool.h>

#define FTP_USER     "xbox"
#define FTP_PASSWORD "xbox"

// FTP clients use several connections at once: one to browse, and one for each file they transfer at the same time.
#define FTP_MAX_SESSIONS 4

bool ftpServerStart(void);
void ftpServerPoll(void); // As often as possible. Everything that uses the hard drive is done here.
void ftpServerStop(void); // Files that are being received are cancelled
int  ftpServerGetConnections(void);

#endif /* NETWORK_FTPSERVER_H_ */
