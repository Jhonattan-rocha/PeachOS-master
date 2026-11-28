#ifndef PEACHOS_STDLIB_H
#define PEACHOS_STDLIB_H

#include <stddef.h>

void* malloc(size_t size);
void free(void* ptr);
void exit(int code) __attribute__((noreturn));

/** Converte para texto num buffer estático (não reentrante). */
char* itoa(int i);
int atoi(const char* str);
int abs(int value);

#endif
