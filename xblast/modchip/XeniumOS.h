// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef _XeniumOS_H_
#define _XeniumOS_H_

// Calls UserBanks_addToList() for each bank that XeniumOS has in its menu, and goes back to the bank we were started from.
// For UserBanks.c. This list is never written.
void XeniumOS_readList(void);

#endif // _XeniumOS_H_
