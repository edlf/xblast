// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef ETHERBOOT_OSDEP_H
#define ETHERBOOT_OSDEP_H

#define __unused  __attribute__((unused))
#define __aligned __attribute__((aligned(16)))

#include "byteswap.h"
#include "io.h"
#include "string.h"
#include <stdint.h>

/* ANSI prototyping macro */
#ifdef __STDC__
#define P(x) x
#else
#define P(x) ()
#endif

#endif
