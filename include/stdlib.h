// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef stdlib_h
#define stdlib_h

#include <limits.h>
#include <stddef.h>

/* haha, don't need ctype.c */
#define isdigit(c) ((c) - '0' + 0U <= 9U)
#define isalpha(c) (((c) | 32) - 'a' + 0U <= 'z' - 'a' + 0U)
#define is_digit   isdigit
#define isupper(c) ((c - 'A') < 26u)
#define isspace(c) (c == ' ' || c == '\t' || c == '\r' || c == '\n')

int           tolower(int ch);

long          strtol(const char* nptr, char** ptr, int base);
unsigned long strtoul(const char* nptr, char** ptr, int base);

void          free(void* ptr);
void*         malloc(size_t size);
void*         calloc(size_t __nmemb, size_t __size);

#define RAND_MAX INT_MAX
int rand(void);

#endif /* #ifndef stdlib.h */
