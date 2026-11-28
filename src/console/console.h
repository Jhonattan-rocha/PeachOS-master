#ifndef PEACHOS_CONSOLE_H
#define PEACHOS_CONSOLE_H

/**
 * @file console.h
 * @brief Saída de texto do kernel: tela VGA + porta serial ao mesmo tempo.
 */

#include <stddef.h>
#include <stdarg.h>
#include <stdint.h>

void console_init(void);
void console_putchar(char c);
void console_write(const char* str, size_t len);

/** Imprime uma string terminada em '\0'. */
void print(const char* str);

/** printf do kernel (veja lib/printf.h para os formatos aceitos). */
int kprintf(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
int kvprintf(const char* fmt, va_list ap);

/** Imprime com uma cor da VGA (a serial recebe o texto puro). */
int kprintf_color(uint8_t color, const char* fmt, ...) __attribute__((format(printf, 2, 3)));

void console_clear(void);

#endif
