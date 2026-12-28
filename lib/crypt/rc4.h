// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef LIB_CRYPT_RC4_H_
#define LIB_CRYPT_RC4_H_

#include <stdint.h>

typedef struct {
    uint8_t table[256];
    uint8_t position;
    uint8_t swapPosition;
} RC4Context;

void RC4Init(RC4Context* context, const uint8_t* key, int keyLength);
void RC4Crypt(RC4Context* context, uint8_t* data, int length); // Encrypts and decrypts, it's the same operation

#endif /* LIB_CRYPT_RC4_H_ */
