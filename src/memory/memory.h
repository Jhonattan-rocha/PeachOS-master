#ifndef PEACHOS_MEMORY_H
#define PEACHOS_MEMORY_H

/**
 * @file memory.h
 * @brief Funções de memória com as mesmas assinaturas da libc.
 *
 * As assinaturas são idênticas às da libc de propósito: o GCC pode gerar
 * chamadas a memcpy/memset/memmove/memcmp por conta própria (ao copiar
 * structs, por exemplo), mesmo com -ffreestanding.
 */

#include <stddef.h>

void* memset(void* ptr, int c, size_t size);
void* memcpy(void* restrict dest, const void* restrict src, size_t len);
void* memmove(void* dest, const void* src, size_t len);
int memcmp(const void* s1, const void* s2, size_t count);

#endif
