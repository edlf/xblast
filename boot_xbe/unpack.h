#ifndef BOOT_XBE_UNPACK_H_
#define BOOT_XBE_UNPACK_H_

// "in" is everything that gzip -n gives. Returns the size of the result, 0 if it's damaged or longer than outMax.
unsigned int unpackGzip(const unsigned char *in, unsigned int inSize, unsigned char *out, unsigned int outMax);

#endif /* BOOT_XBE_UNPACK_H_ */
