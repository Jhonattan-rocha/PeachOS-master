#ifndef PEACHOS_USER_STRING_H
#define PEACHOS_USER_STRING_H

/**
 * @file string.h
 * @brief Strings para programas: tudo de lib/string.h + strtok.
 */

#include "lib/string.h"

/** Divide @p str em tokens (comportamento padrão do C: str != NULL reinicia). */
char* strtok(char* str, const char* delimiters);

/** Cópia em memória nova (malloc). NULL se faltar memória. */
char* strdup(const char* str);
char* strndup(const char* str, size_t max);

#endif
