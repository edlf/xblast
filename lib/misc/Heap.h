// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef LIB_MISC_HEAP_H_
#define LIB_MISC_HEAP_H_

// Before anything uses malloc(). Forgets everything that was allocated.
void initHeap(void);

#endif /* LIB_MISC_HEAP_H_ */
