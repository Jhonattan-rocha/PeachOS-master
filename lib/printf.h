#ifndef PEACHOS_LIB_PRINTF_H
#define PEACHOS_LIB_PRINTF_H

/**
 * @file printf.h
 * @brief Formatação de texto estilo printf, sem nenhuma E/S.
 *
 * É o núcleo do kprintf (kernel) e do printf (userland). Suporta:
 *   %d %i %u %x %X %o %c %s %p %%
 *   flags '-' (alinha à esquerda) e '0' (preenche com zeros), largura
 *   (número ou '*'), precisão para strings (%.5s) e o modificador 'l'.
 */

#include <stdarg.h>
#include <stddef.h>

/**
 * Formata em @p buf (no máximo size-1 caracteres + '\0').
 * Devolve quantos caracteres a saída completa teria (como o C99).
 */
int vsnprintf(char* buf, size_t size, const char* fmt, va_list ap);

int snprintf(char* buf, size_t size, const char* fmt, ...)
    __attribute__((format(printf, 3, 4)));

#endif
