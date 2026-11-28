#ifndef PEACHOS_LIB_STRING_H
#define PEACHOS_LIB_STRING_H

/**
 * @file string.h
 * @brief Strings e memória — compartilhado entre kernel e userland.
 *
 * As funções com nome da libc têm a MESMA assinatura e o MESMO
 * comportamento da libc (inclusive strncpy, que não garante o '\0').
 * Para copiar com segurança use strlcpy, que sempre termina a string.
 */

#include <stddef.h>

void* memset(void* ptr, int c, size_t size);
void* memcpy(void* restrict dest, const void* restrict src, size_t len);
void* memmove(void* dest, const void* src, size_t len);
int memcmp(const void* s1, const void* s2, size_t count);

size_t strlen(const char* str);
size_t strnlen(const char* str, size_t max);
int strcmp(const char* s1, const char* s2);
int strncmp(const char* s1, const char* s2, size_t n);
char* strcpy(char* restrict dest, const char* restrict src);
char* strncpy(char* restrict dest, const char* restrict src, size_t n);
char* strcat(char* restrict dest, const char* restrict src);
char* strchr(const char* str, int c);
char* strrchr(const char* str, int c);

char* strncat(char* restrict dest, const char* restrict src, size_t n);
char* strstr(const char* haystack, const char* needle);
char* strpbrk(const char* str, const char* accept);
size_t strspn(const char* str, const char* accept);
size_t strcspn(const char* str, const char* reject);
void* memchr(const void* ptr, int c, size_t n);

/**
 * Copia no máximo size-1 bytes e SEMPRE termina com '\0' (se size > 0).
 * Devolve strlen(src): se o retorno for >= size, houve truncamento.
 */
size_t strlcpy(char* restrict dest, const char* restrict src, size_t size);

/** Como strlcpy, mas concatena. Devolve o tamanho que a string teria. */
size_t strlcat(char* restrict dest, const char* restrict src, size_t size);

/** strncmp sem diferenciar maiúsculas de minúsculas (ASCII). */
int istrncmp(const char* s1, const char* s2, size_t n);

/** strcmp sem diferenciar maiúsculas de minúsculas (ASCII). */
int istrcmp(const char* s1, const char* s2);

#endif
