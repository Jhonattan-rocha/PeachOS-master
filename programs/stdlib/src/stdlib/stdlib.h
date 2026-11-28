#ifndef PEACHOS_STDLIB_H
#define PEACHOS_STDLIB_H

#include <stddef.h>
#include "lib/convert.h"   /* strtol, strtoul */

/**
 * Alocador de memória da libpeach (stdlib/malloc.c).
 *
 * Os blocos vêm do heap do processo, que cresce com sbrk(). malloc(0)
 * devolve NULL. free() de um ponteiro que não veio do malloc, ou liberado
 * duas vezes, encerra o programa com código 134 e uma mensagem.
 */
void* malloc(size_t size);
void free(void* ptr);
void* realloc(void* ptr, size_t size);
void* calloc(size_t count, size_t size);

/** Confere a estrutura inteira do heap: 0 se consistente, -1 se corrompida. */
int malloc_check(void);

struct malloc_stats
{
    size_t heap_bytes;     /**< tamanho total obtido com sbrk  */
    size_t free_bytes;     /**< bytes em blocos livres          */
    size_t free_blocks;    /**< quantidade de blocos livres     */
};
void malloc_get_stats(struct malloc_stats* out);

void exit(int code) __attribute__((noreturn));
/** Encerra com código 134 (como o SIGABRT do Unix). */
void abort(void) __attribute__((noreturn));

/** Converte para texto num buffer estático (não reentrante). */
char* itoa(int i);
int atoi(const char* str);
int abs(int value);

#endif
