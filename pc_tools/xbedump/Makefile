# SPDX-License-Identifier: GPL-2.0-or-later

FLAGS   = -O2 -Wall -Wextra -Werror -I../../lib/crypt
OBJECTS = main.o xbedump.o xbevalidate.o signature.o bigNumber.o sha1.o

# The same one as in the firmware
vpath sha1.c ../../lib/crypt

xbe: $(OBJECTS)
	gcc -o $@ $(OBJECTS)

%.o: %.c $(wildcard *.h) ../../lib/crypt/sha1.h Makefile
	gcc $(FLAGS) -o $@ -c $<

clean:
	rm -f *.o xbe

.PHONY: clean
