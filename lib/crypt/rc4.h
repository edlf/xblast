/* rc4.h */
#ifndef RC4_HEADER_INCLUDED
#define RC4_HEADER_INCLUDED

#include <stdint.h>

typedef struct rc4_key {
    uint8_t state[256];
    uint8_t x;
    uint8_t y;
} rc4_key;

void rc4_prepare_key(uint8_t *key_data_ptr, int key_data_len, rc4_key *key);
void rc4_crypt(uint8_t *buffer_ptr, int buffer_len, rc4_key *key);

#endif /* RC4_HEADER_INCLUDED */
