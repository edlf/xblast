/*
 * Interface calls to BIOS
 *
 * 2003-06-21 Georg Acher (georg@acher.org)
 *
 */

#include "boot.h"
#include "stdio.h"
#include "string.h"

// There is no vsnprintf. The longest string formatted here is made of two USB
// string descriptors (126 characters each at most) and a couple of numbers.
int zxsnprintf(char *buffer, size_t s, char *fmt, ...) {
    va_list ap;
    int     x;
    size_t  len;
    char    temp[512];
    va_start(ap, fmt);
    x = vsprintf(temp, fmt, ap);
    va_end(ap);
    if (s) {
        len = (size_t)x < s ? (size_t)x : s - 1;
        memcpy(buffer, temp, len);
        buffer[len] = 0;
    }
    return x;
}
