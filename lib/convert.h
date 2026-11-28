#ifndef PEACHOS_LIB_CONVERT_H
#define PEACHOS_LIB_CONVERT_H

/**
 * @file convert.h
 * @brief Texto → número, com a semântica do C padrão.
 *
 * base 0 detecta o prefixo: "0x" = 16, "0" = 8, senão 10. Espaços no começo
 * são ignorados. Se @p end não for NULL, recebe onde a conversão parou
 * (igual a @p str se nenhum dígito foi lido). Valores fora da faixa saturam
 * em LONG_MIN/LONG_MAX/ULONG_MAX.
 */

long strtol(const char* str, char** end, int base);
unsigned long strtoul(const char* str, char** end, int base);

#endif
