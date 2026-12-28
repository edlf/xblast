# SPDX-License-Identifier: GPL-2.0-or-later

CXX       = g++
OPT       = -O2
FLAGS     = $(OPT) -ansi -Wall -Wextra -pedantic -I../../lib/crypt

THINGS =  bigNumber.o sha1.o xboxlib.o xbedump.o  xbevalidate.o main.o 

# One after the other, also with make -j
all:
	$(MAKE) clean
	$(MAKE) xbe

%.o	: %.c
	${CXX} ${FLAGS} -o $@ -c $<

# The same as the firmware
sha1.o: ../../lib/crypt/sha1.c
	gcc $(OPT) -Wall -I../../lib/crypt -o $@ -c $<

xbe: ${THINGS}
	${CXX} -o $@ ${THINGS}
clean:
	-rm -f *.o  xbe core
