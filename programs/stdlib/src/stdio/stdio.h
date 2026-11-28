#ifndef PEACHOS_STDIO_H
#define PEACHOS_STDIO_H

#include <stdarg.h>
#include "lib/printf.h"

int putchar(int c);
int puts(const char* str);
int getchar(void);

int printf(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
int vprintf(const char* fmt, va_list ap);

/** printf para um descritor de arquivo (1 = tela, ou um arquivo aberto). */
int dprintf(int fd, const char* fmt, ...) __attribute__((format(printf, 2, 3)));
int vdprintf(int fd, const char* fmt, va_list ap);

#endif
