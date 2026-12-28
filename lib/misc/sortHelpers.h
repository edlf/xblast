// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * sortHelpers.h
 *
 *  Created on: Sep 15, 2016
 *      Author: bennyboy
 */

#ifndef LIB_MISC_SORTHELPERS_H_
#define LIB_MISC_SORTHELPERS_H_

// Negative if a comes before b, positive if it comes after it. Numbers are sorted by value: "game2", "game10".
int compareFileNames(const char* a, const char* b);
int _strncasecmp(const char* sz1, const char* sz2, int nMax);

#endif /* LIB_MISC_SORTHELPERS_H_ */
