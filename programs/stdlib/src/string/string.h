#ifndef PEACHOS_USER_STRING_H
#define PEACHOS_USER_STRING_H

/**
 * @file string.h
 * @brief Strings para programas: tudo de lib/string.h + strtok.
 */

#include "lib/string.h"

/** Divide @p str em tokens (comportamento padrão do C: str != NULL reinicia). */
char* strtok(char* str, const char* delimiters);

/** Nomes POSIX para a comparação sem diferenciar maiúsculas (ASCII). */
static inline int strcasecmp(const char* a, const char* b) { return istrcmp(a, b); }
static inline int strncasecmp(const char* a, const char* b, size_t n) { return istrncmp(a, b, n); }

/** Cópia em memória nova (malloc). NULL se faltar memória. */
char* strdup(const char* str);
char* strndup(const char* str, size_t max);

#endif
