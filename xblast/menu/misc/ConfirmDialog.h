// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * ConfirmDialog.h
 *
 *  Created on: Sep 14, 2016
 *      Author: bennyboy
 */

#ifndef MENU_MISC_CONFIRMDIALOG_H_
#define MENU_MISC_CONFIRMDIALOG_H_

#include <stdbool.h>

// Returns true if the user confirms, false to cancel
bool        ConfirmDialog(const char* question);

// Isn't asked again once confirmed, until the menu is closed. For settings that change with each press of left or right.
bool        ConfirmDialogOnce(const char* question);

// Set the first character to 0 to ask it again
extern char lastConfirmedQuestion[100];

#endif /* MENU_MISC_CONFIRMDIALOG_H_ */
