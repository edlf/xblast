// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef ETHERBOOT_BYTESWAP_H
#define ETHERBOOT_BYTESWAP_H

/* The Xbox is little endian, like the network card */
#define htons(x)       __builtin_bswap16(x)
#define cpu_to_le32(x) (x)
#define cpu_to_le16(x) (x)
#define le16_to_cpu(x) (x)

#endif /* ETHERBOOT_BYTESWAP_H */
